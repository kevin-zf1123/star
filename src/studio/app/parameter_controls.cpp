#include "app.hpp"
#include "../../tools/tool_parameters.hpp"
#include "../../tools/object_targets.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <locale>
#include <sstream>
#include <type_traits>
#include <utility>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Widget;
using ui::Kind;
using Box = ui::Rect;
using Field = parameters::Field;
using Edit = std::function<void(ProcessSettings&)>;
std::vector<std::string> split_choices(const std::string& text) {
    std::vector<std::string> result;
    for (std::size_t at = 0; at < text.size();) {
        auto end = text.find('|', at);
        result.push_back(text.substr(at, end - at));
        if (end == text.npos)
            break;
        at = end + 1;
    }
    return result;
}
std::string decimal(double v) {
    std::array<char, 48> text{};
    auto end = std::to_chars(text.data(), text.data() + text.size(), v, std::chars_format::general, 8);
    return {text.data(), end.ptr};
}
std::string color_name(ToolColor color) {
    char text[12]{};
    std::snprintf(text, sizeof(text), "#%02X%02X%02X", color.channels[0] >> 24, color.channels[1] >> 24,
                  color.channels[2] >> 24);
    return text;
}
ToolColor color_from(unsigned rgb) {
    ToolColor color;
    for (int i = 0; i < 3; ++i)
        color.channels[i] = ((rgb >> (16 - 8 * i)) & 255u) * 0x01010101u;
    return color;
}
struct Editor {
    App* app;
    Tool family;
    std::string id;
    const ToolRecipe* output;
    void change(Edit set, bool layout = true) const {
        if (app->gesture || app->helper_drag || app->options.tool != family)
            return;
        const auto current = app->keys.current(family);
        if (!id.empty() && id != current)
            return;
        auto* slot = app->keys.ensure_slot(family, app->options);
        if (!slot || slot->output() != output)
            return;
        set(slot->options.process);
        auto& p = slot->options.process;
        if (output->output == Output::Divide)
            p.input = p.parameters.cut_curve ? Form::Polyline : Form::Line;
        if (output->output == Output::Tail || output->output == Output::Thought)
            p.input = p.parameters.tail_curve ? Form::Polyline : Form::Line;
        if (output->tool == Tool::Text) {
            p.view.font = p.parameters.font_family;
            p.view.text_size = unsigned(std::max(1l, std::lround(p.parameters.font_size)));
        }
        app->options.process = p;
        app->queue_input_settings();
        app->rebuild |= layout;
        app->cursor_dirty = true;
        if (app->scene().contains(Canvas))
            app->scene().invalidate(Canvas);
    }
};
}  // namespace
void App::area_adjustments(const Subtool& item, float w, float& y) {
    const Editor edit{this, options.tool, item.id, item.output()};
    auto& cfg = item.options.process;
    const bool flood = cfg.input == Form::Flood;
    auto control = [&](Id id, const char* key, bool value, bool active, Edit change) {
        property_key(key);
        Widget box{id, PropertyBody, Kind::Button, {12, y, w, 28}};
        box.selected = false;
        box.enabled = active;
        box.plain = true;
        box.accessible_name = tr(key);
        box.paint = [this, title = tr(key), active, value](auto& p, Box b) {
            auto colors = ui::palette(scene().theme());
            Box check{b.x + 2, b.y + 5, 18, 18};
            p.control(check, value && active ? colors.accent : colors.background, 4, value && active, colors.edge, 1);
            if (value)
                glyph(p, check, Glyph::Check, active ? colors.on_accent : colors.secondary, 13);
            p.text({b.x + 26, b.y, b.w - 26, b.h}, title, active ? colors.ink : colors.secondary, 13);
        };
        box.on_event = [edit, change](auto&, Id, const auto& ev) {
            if (ev.type == ui::Input::Action)
                edit.change(change);
        };
        put(std::move(box));
        y += 28;
    };
    auto value = [&](Id id, const char* name, double low, double high, double step, double initial, bool on,
                     std::function<void(ProcessSettings&, double)> set) {
        const auto side = std::min(72.f, w * .45f);
        const auto quantize = [=](double v) { return std::clamp(std::round(v / step) * step, low, high); };
        Widget drag{id, PropertyBody, Kind::Slider, {12, y - 2, w - side - 5, 28}};
        drag.minimum = low;
        drag.maximum = high;
        drag.value = initial;
        drag.enabled = on;
        drag.accessible_name = tr(name);
        drag.on_event = [this, id, edit, set, quantize](auto& s, Id source, const auto& ev) {
            if (ev.type != ui::Input::Change)
                return;
            auto v = quantize(s.get(source).value);
            edit.change([&](auto& cfg) { set(cfg, v); }, false);
            sync_text(id + 1024, decimal(v));
        };
        put(std::move(drag));
        Widget box{id + 1024, PropertyBody, Kind::TextField, {12 + w - side, y - 2, side, 28}, 0, decimal(initial)};
        box.enabled = on;
        box.accessible_name = tr(name);
        box.on_event = [this, id, edit, set, quantize, low, high, step](auto& s, Id source, const auto& ev) {
            if (ev.type == ui::Input::Blur) {
                rebuild = true;
                return;
            }
            bool arrow = ev.type == ui::Input::KeyDown && (ev.key == ui::Key::Up || ev.key == ui::Key::Down);
            if (ev.type != ui::Input::Change && !arrow)
                return;
            std::istringstream stream(s.get(source).text);
            stream.imbue(std::locale::classic());
            double v;
            if (!(stream >> v) || !stream.eof() || !std::isfinite(v))
                return;
            if (arrow)
                v += ev.key == ui::Key::Up ? step : -step;
            if (v < low || v > high)
                return;
            v = quantize(v);
            edit.change([&](auto& cfg) { set(cfg, v); }, false);
            sync_value(id, v);
            for (auto other : panels.all(id + 1024))
                if ((arrow || other != source) && s.contains(other))
                    s.set_text(other, decimal(v));
        };
        put(std::move(box));
        y += 32;
    };
    if (flood)
        control(25550, "studioTools.contiguous", cfg.contiguous, true, [](auto& p) { p.contiguous = !p.contiguous; });
    if ((flood && cfg.contiguous) ||
        (!flood && cfg.closed != ClosedTarget::Soft && cfg.closed != ClosedTarget::Colors)) {
        control(25551, "studioTools.hole", cfg.closes(), true, [](auto& p) { p.close_gaps(!p.closes()); });
        --y;
        value(25552, "studioTools.hole", 0, 64, 1, cfg.dormant_gap.value_or(cfg.gap), cfg.closes(),
              [](auto& p, double n) {
                  p.gap = unsigned(n);
                  p.gap_zero = !p.gap;
              });
        control(25553, "studioTools.narrow", cfg.narrow, cfg.closes(), [](auto& p) { p.narrow = !p.narrow; });
    }
    property_key("studioTools.tolerance");
    label(25546, PropertyBody, {13, y, w - 4, 23}, tr("studioTools.tolerance"), 13);
    y += 23;
    value(25547, "studioTools.tolerance", 0, 100, .1, cfg.margin_percent(), true, [](auto& p, double v) {
        p.color_margin = v;
        p.tolerance = unsigned(std::lround(v * 255 / 100));
    });
    control(25543, "studioTools.grow", cfg.expands(), true, [](auto& p) { p.expand_region(!p.expands()); });
    --y;
    value(25544, "studioTools.grow", -64, 64, 1, cfg.dormant_grow.value_or(cfg.grow), cfg.expands(),
          [](auto& p, double n) {
              p.grow = int(n);
              p.grow_zero = !p.grow;
          });
    property_key("25545");
    Widget method{25545, PropertyBody, Kind::Dropdown, {12, y, w, 31}};
    method.items = {tr("studioTools.square"), tr("studioTools.round"), tr("studioTools.darkest")};
    method.enabled = cfg.expands();
    method.value = cfg.corners;
    method.on_event = [edit](auto& s, Id id, const auto& ev) {
        if (ev.type == ui::Input::Change)
            edit.change([&](auto& p) { p.corners = unsigned(s.get(id).value); });
    };
    put(std::move(method));
    y += 35;
    control(25554, "studioTools.connectivity", cfg.diagonal, true, [](auto& p) { p.diagonal = !p.diagonal; });
    if (flood)
        control(25555, "studioTools.symmetry", cfg.snap_symmetry, true,
                [](auto& p) { p.snap_symmetry = !p.snap_symmetry; });
    property_group("brush.aa");
    control(25556, "studioTools.aa", cfg.anti_alias, true, [](auto& p) { p.anti_alias = !p.anti_alias; });
}
void App::tool_parameters(float width, float& y) {
    const auto family = options.tool;
    auto selected = std::string(keys.current(family));
    const auto slot = keys.slot(selected);
    const auto* desc = slot ? slot->output() : native_output(family);
    if (!desc)
        return;
    const Editor edit{this, family, selected, desc};
    ProcessSettings fallback;
    if (!slot)
        fallback = ProcessSettings::from(*desc);
    const auto& settings = slot ? slot->options.process : fallback;
    const auto& data = settings.parameters;
    constexpr Id base = Id{1} << 44;
    const auto dpi = project.active_id() ? owner_dpi() : 200.;
    std::size_t index = 0;
    const bool narrow = width < 311;
    for (const auto& spec : parameters::fields()) {
        const auto id = base + index++ * 16;
        if (!spec.applies(*desc, settings.input) || !spec.visible(data))
            continue;
        if (spec.scope == parameters::Scope::Light && free_transform && free_transform->lighting())
            continue;
        const auto key = std::string("toolParam.") + spec.wire;
        const auto title = tr(key);
        const bool enabled = spec.enabled(data);
        property_group(spec.section);
        const bool initial =
            spec.pin &&
            (spec.pin == 3200 || spec.pin == 3310 || spec.pin == 3322 || spec.pin == 3510 || spec.pin == 6010 ||
             spec.pin == 6210 || spec.pin == 5500 || spec.pin == 5510 || spec.pin == 5511 || spec.pin == 7000 ||
             spec.pin == 7001 || spec.pin == 7002 || spec.pin == 7004 || spec.pin == 9000 || spec.pin == 4521 ||
             spec.pin == 4501 || spec.pin == 4530 || spec.pin == 8000);
        const auto group = std::string_view(spec.section);
        property_key(key, initial, group.ends_with("3d") ? "detail.export3D" : "");
        auto place = [&](Widget w) {
            w.enabled = enabled;
            w.accessible_name = title;
            if (w.tip.empty())
                w.tip = title;
            put(std::move(w));
        };
        const bool selectable = spec.member == parameters::Member{&ToolParameters::object_targets};
        if (selectable || spec.member == parameters::Member{&ToolParameters::blank_gestures}) {
            const auto view = panels.building;
            const auto expanded = selectable ? &PanelView::object_types_open : &PanelView::object_actions_open;
            const bool open = panels.layout.panels.at(view).*expanded;
            button(
                id, PropertyBody, {12, y, width, 31}, title + (open ? "  ▴" : "  ▾"),
                [this, view, expanded] {
                    auto& active = panels.layout.panels.at(view).*expanded;
                    active = !active;
                    rebuild = true;
                },
                open);
            y += 35;
            if (!open)
                continue;
            const auto field = std::get<unsigned ToolParameters::*>(spec.member);
            const auto value = data.*field;
            struct Choice {
                unsigned flag;
                const char* label;
            };
            constexpr Choice types[]{{objects::raster, "object.raster"},   {objects::vector, "object.vector"},
                                     {objects::image, "object.image"},     {objects::model, "object.model"},
                                     {objects::text, "object.text"},       {objects::balloon, "object.balloon"},
                                     {objects::frame, "object.frame"},     {objects::gradient, "object.gradient"},
                                     {objects::solid, "object.solid"},     {objects::ruler, "object.ruler"},
                                     {objects::effects, "object.effects"}, {objects::camera, "object.camera"}};
            constexpr Choice actions[]{{objects::switch_layer, "object.otherLayer"},
                                       {objects::drag_model, "object.modelDrag"},
                                       {objects::parallel, "object.direction"},
                                       {objects::range, "object.rectangle"}};
            auto choices = selectable ? std::span<const Choice>(types) : std::span<const Choice>(actions);
            const unsigned columns = selectable && width >= 294 ? 2 : 1;
            const auto step = (width - 4) / columns;
            for (std::size_t n = 0; n < choices.size(); ++n) {
                auto [flag, name] = choices[n];
                property_key(key, initial);
                auto text = tr(name);
                auto on = bool(value & flag);
                Widget option{id + 1 + n, PropertyBody, Kind::Button, {14 + step * (n % columns), y, step - 3, 28}};
                option.plain = true;
                option.accessible_name = text;
                option.tip = (selectable && (flag == objects::model || flag == objects::camera)) ||
                                     (!selectable && flag == objects::drag_model)
                                 ? tr("object.cspOnly")
                                 : text;
                option.paint = [this, text, on](auto& p, Box b) {
                    auto c = ui::palette(scene().theme());
                    Box square{b.x + 3, b.y + 5, 18, 18};
                    p.control(square, on ? c.accent : c.background, 4, on, c.edge, 1);
                    if (on)
                        glyph(p, square, Glyph::Check, c.on_accent, 13);
                    p.text({b.x + 27, b.y, b.w - 27, b.h}, text, c.ink, 12);
                };
                option.on_event = [edit, field, flag, selectable](auto&, Id, const auto& e) {
                    if (e.type != ui::Input::Action)
                        return;
                    edit.change([&](auto& cfg) {
                        auto& bits = cfg.parameters.*field;
                        bits ^= flag;
                        if (!selectable && (bits & objects::range) && !(bits & objects::range_modes))
                            bits |= objects::in_layer;
                    });
                };
                put(std::move(option));
                if ((n + 1) % columns == 0 || n + 1 == choices.size())
                    y += 29;
            }
            if (!selectable) {
                constexpr std::array modes{objects::layers, objects::in_layer, objects::points};
                property_key(key, initial);
                Widget choice{id + 6, PropertyBody, Kind::Dropdown, {32, y, width - 20, 30}};
                choice.items = split_choices(tr("object.dragTargets"));
                choice.accessible_name = tr("object.rectangle");
                choice.value = (value & objects::layers) ? 0 : (value & objects::points) ? 2 : 1;
                choice.enabled = value & objects::range;
                choice.on_event = [edit, field, modes](auto& s, Id id, const auto& e) {
                    if (e.type != ui::Input::Change)
                        return;
                    edit.change([&](auto& cfg) {
                        auto& bits = cfg.parameters.*field;
                        bits = (bits & ~objects::range_modes) | modes.at(std::size_t(s.get(id).value));
                    });
                };
                put(std::move(choice));
                y += 35;
            }
            continue;
        }
        if (auto flag = std::get_if<bool ToolParameters::*>(&spec.member)) {
            auto member = *flag;
            const auto on = data.*member;
            Widget toggle{id, PropertyBody, Kind::Button, {12, y, width, 30}};
            toggle.selected = false;
            toggle.plain = true;
            toggle.paint = [this, on, enabled, title](ui::Painter& p, Box b) {
                auto colors = ui::palette(scene().theme());
                Box box{b.x + 3, b.y + 5, 20, 20};
                p.control(box, on && enabled ? colors.accent : colors.background, 4, on && enabled,
                          colors.edge, 1);
                if (on)
                    glyph(p, box, Glyph::Check, enabled ? colors.on_accent : colors.secondary, 14);
                p.text({b.x + 31, b.y, b.w - 31, b.h}, title, enabled ? colors.ink : colors.secondary, 13);
            };
            toggle.on_event = [edit, member](auto&, Id, const auto& e) {
                if (e.type == ui::Input::Action)
                    edit.change([&](auto& cfg) {
                        auto& value = cfg.parameters.*member;
                        value = !value;
                    });
            };
            place(std::move(toggle));
            y += 35;
            if (member == &ToolParameters::include_outline && on) {
                property_key("toolParam.IncludeFillColor", false, "detail.edgeHint");
                const auto pitch = std::min(43.f, (width - 4) / 6);
                for (std::size_t i = 0; i < data.boundary_colors.size(); ++i) {
                    const auto& item = data.boundary_colors[i];
                    Widget color{id + 1 + i, PropertyBody, Kind::Button, {14 + i * pitch, y, pitch - 2, 29}};
                    color.plain = true;
                    color.tip = tr("detail.edgeHint");
                    color.accessible_name = tr("toolParam.IncludeFillColor") + " " + std::to_string(i + 1);
                    color.paint = [item](auto& p, Box b) {
                        const auto& c = item.color.channels;
                        p.box(b.inset(2), ui::Color::rgb(((c[0] >> 24) << 16) | ((c[1] >> 24) << 8) | (c[2] >> 24)), 4,
                              ui::Color::rgb(0x888888), 1);
                        if (item.disabled)
                            p.line({b.x + 3, b.y + b.h - 3}, {b.x + b.w - 3, b.y + 3}, ui::Color::rgb(0x9a4f5d), 2);
                    };
                    color.on_event = [this, edit, i](auto&, Id, const auto& e) {
                        if (e.type == ui::Input::Action)
                            edit.change([&](auto& cfg) {
                                auto& value = cfg.parameters.boundary_colors[i];
                                if (value.disabled)
                                    value.color = color_from(ink_colors[ink_index]);
                                value.disabled = !value.disabled;
                            });
                    };
                    put(std::move(color));
                }
                y += 34;
            }
            continue;
        }
        bool measured = std::holds_alternative<ToolMeasure ToolParameters::*>(spec.member);
        const bool full = narrow && (measured || spec.choices || title.size() > 30);
        const float side = full ? 0.f : std::min(165.f, width * .42f), start = 12 + side;
        const float available = width - side;
        place({id, PropertyBody, Kind::Label, {12, y, full ? width : side - 4, full ? 23.f : 30.f}, 0, title});
        if (full)
            y += 23;
        const Box field{start, y, available, 30};
        auto member = spec.member;
        auto adjust = [edit, member](double v, bool layout) {
            edit.change(
                [&](auto& cfg) {
                    std::visit(
                        [&](auto key) {
                            auto& target = cfg.parameters.*key;
                            using T = std::remove_cvref_t<decltype(target)>;
                            if constexpr (std::is_arithmetic_v<T>)
                                target = static_cast<T>(v);
                            else if constexpr (std::is_same_v<T, ToolMeasure>)
                                target.value = v;
                        },
                        member);
                    if (member == parameters::Member{&ToolParameters::curve_kind} && cfg.input == Form::Cubic)
                        cfg.input = Form::Polyline;
                },
                layout);
        };
        if (spec.choices) {
            const auto value = data.*std::get<int ToolParameters::*>(member);
            Widget choice{id + 1, PropertyBody, Kind::Dropdown, field};
            choice.items = split_choices(tr(spec.choices));
            choice.value = value;
            choice.flip_choices = true;
            choice.on_event = [adjust](auto& s, Id id, const auto& e) {
                if (e.type == ui::Input::Change)
                    adjust(s.get(id).value, true);
            };
            place(std::move(choice));
        } else if (auto text = std::get_if<std::string ToolParameters::*>(&member)) {
            Widget entry{id + 1, PropertyBody, Kind::TextField, field, 0, data.**text};
            entry.on_event = [this, edit, field = *text, local = id + 1](auto& s, Id id, const auto& e) {
                if (e.type != ui::Input::Change)
                    return;
                const auto value = s.get(id).text;
                if (value.size() > 1024 || value.find('\0') != value.npos)
                    return;
                edit.change([&](auto& cfg) { cfg.parameters.*field = value; }, false);
                for (auto other : panels.all(local))
                    if (other != id && s.contains(other))
                        s.set_text(other, value);
            };
            place(std::move(entry));
        } else if (auto color = std::get_if<ToolColor ToolParameters::*>(&member)) {
            auto value = data.**color;
            const auto cell = std::min(32.f, available * .25f);
            Widget swatch{id + 2, PropertyBody, Kind::Button, {start, y, cell, 30}};
            swatch.paint = [value](auto& painter, Box b) {
                painter.box(b.inset(2),
                            ui::Color::rgb(((value.channels[0] >> 24) << 16) | ((value.channels[1] >> 24) << 8) |
                                           (value.channels[2] >> 24)),
                            5);
            };
            swatch.tip = tr("detail.useCurrentInk");
            swatch.on_event = [this, edit, field = *color](auto&, Id, const auto& e) {
                if (e.type == ui::Input::Action)
                    edit.change([&](auto& cfg) { cfg.parameters.*field = color_from(ink_colors[ink_index]); });
            };
            place(std::move(swatch));
            Widget entry{id + 1, PropertyBody,     Kind::TextField, {start + cell + 5, y, available - cell - 5, 30},
                         0,      color_name(value)};
            entry.on_event = [edit, field = *color](auto& s, Id id, const auto& e) {
                if (e.type == ui::Input::Blur) {
                    edit.app->rebuild = true;
                    return;
                }
                if (e.type != ui::Input::Change)
                    return;
                auto value = std::string_view(s.get(id).text);
                if (value.starts_with('#'))
                    value.remove_prefix(1);
                unsigned rgb{};
                auto end = std::from_chars(value.data(), value.data() + value.size(), rgb, 16);
                if (value.size() != 6 || end.ec != std::errc{} || end.ptr != value.data() + value.size())
                    return;
                edit.change([&](auto& cfg) { cfg.parameters.*field = color_from(rgb); }, false);
            };
            place(std::move(entry));
        } else {
            double value = std::visit(
                [&](auto key) -> double {
                    const auto& v = data.*key;
                    using T = std::remove_cvref_t<decltype(v)>;
                    if constexpr (std::is_arithmetic_v<T>)
                        return v;
                    if constexpr (std::is_same_v<T, ToolMeasure>)
                        return v.value;
                    return 0;
                },
                member);
            const auto unit = measured ? std::max(46.f, std::min(74.f, available * .29f)) : 0.f;
            auto free = available - unit;
            const bool bits = std::holds_alternative<unsigned ToolParameters::*>(member);
            auto number = free < 103 || bits ? free : std::clamp(free * .37f, 49.f, 85.f);
            const auto lo = std::min(value, spec.lo), hi = std::max(value, spec.hi);
            const auto step = spec.step;
            auto limit = [lo, hi, step](double n) { return std::clamp(std::round(n / step) * step, lo, hi); };
            const bool log = lo >= 0 && hi > 1000 && value >= 0;
            auto from = [log, hi](double t) { return log ? std::expm1(t * std::log1p(hi)) : t; };
            auto to = [log, hi](double v) { return log ? std::log1p(v) / std::log1p(hi) : v; };
            if (free > number) {
                Widget slider{id + 2, PropertyBody, Kind::Slider, {start, y, free - number - 6, 30}};
                slider.minimum = to(lo);
                slider.maximum = to(hi);
                slider.value = to(value);
                slider.on_event = [this, from, limit, adjust, local = id + 1](auto& s, Id id, const auto& e) {
                    if (e.type != ui::Input::Change)
                        return;
                    const auto n = limit(from(s.get(id).value));
                    adjust(n, false);
                    sync_text(local, decimal(n));
                };
                place(std::move(slider));
            }
            Widget entry{id + 1, PropertyBody,  Kind::TextField, {start + free - number, y, number, 30},
                         0,      decimal(value)};
            entry.on_event = [this, edit, lo, hi, value, step, adjust, limit, to, local = id + 1,
                              bits](auto& s, Id id, const auto& ev) {
                const bool arrow = ev.type == ui::Input::KeyDown && (ev.key == ui::Key::Up || ev.key == ui::Key::Down);
                if (ev.type == ui::Input::Blur) {
                    rebuild = true;
                    return;
                }
                if (ev.type != ui::Input::Change && !arrow)
                    return;
                auto str = std::string_view(s.get(id).text);
                double n{};
                std::istringstream input{std::string(str)};
                input.imbue(std::locale::classic());
                if (!(input >> n) || !input.eof() || !std::isfinite(n)) {
                    if (!arrow)
                        return;
                    n = value;
                }
                if (arrow)
                    n = limit(n + (ev.key == ui::Key::Up ? step : -step));
                if (n < lo || n > hi)
                    return;
                if (step == 1)
                    n = std::round(n);
                adjust(n, false);
                if (!bits)
                    sync_value(local + 1, to(n));
                for (auto other : panels.all(local))
                    if ((arrow || other != id) && s.contains(other))
                        s.set_text(other, decimal(n));
            };
            place(std::move(entry));
            if (measured) {
                auto field = std::get<ToolMeasure ToolParameters::*>(member);
                Widget units{id + 3, PropertyBody, Kind::Dropdown, {start + free + 4, y, unit - 4, 30}};
                units.items = {"px", "cm", "mm", "in", "pc", "pt", "Q", "TeX pt", "Didot"};
                units.flip_choices = true;
                units.value = (data.*field).unit;
                units.on_event = [edit, dpi, field](auto& s, Id id, const auto& e) {
                    if (e.type == ui::Input::Change)
                        edit.change([&](auto& cfg) {
                            auto& m = cfg.parameters.*field;
                            const auto pixels = m.pixels(dpi);
                            m.unit = int(s.get(id).value);
                            m.value = 1;
                            m.value = pixels / m.pixels(dpi);
                        });
                };
                place(std::move(units));
            }
        }
        y += 35;
    }
}
}  // namespace retas::studio
