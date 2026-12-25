#include "app.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <locale>
#include <sstream>
#include <type_traits>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Kind;
using ui::Widget;
std::string number_text(double v, int precision) {
    char out[64];
    const auto [end, error] = std::to_chars(out, out + sizeof(out), v, std::chars_format::fixed, precision);
    return error == std::errc{} ? std::string(out, end) : std::string{};
}
}  // namespace

void App::save_correction_options() {
    cursor_dirty = rebuild = true;
    if (polygon_pending())
        cancel_helpers();
    if (opts.settings.empty() || settings_error || !opts.capture.empty())
        return;
    if (!input_error)
        write_input_settings(keys, options);
}

void App::correction_options(Tool tool, float w, float& y, Subtool* slot) {
    auto& joint = slot ? slot->options.joint : keys.joint;
    auto& controls = slot ? slot->options.join_controls : options.join_controls;
    const auto panel = panels.building;
    auto join_control = [&](Id id) -> std::optional<JoinParameter> {
        if (tool == Tool::Join) {
            if (id == 24616 && (joint.correct_join || joint.pair_endpoints))
                return JoinParameter::Gap;
            if (id == 24692)
                return JoinParameter::Distance;
            if (id == 24696)
                return JoinParameter::Weight;
        }
        return {};
    };
    auto& smooth = slot ? slot->options.smooth : keys.smooth;
    auto& width = slot ? slot->options.width : options.width;
    auto& push = slot ? slot->options.push : options.push;
    const bool metric = keys.size_unit(options.tool).value_or(options.physical_width);
    const float left = 12;
    auto save = [this] { save_correction_options(); };
    auto check = [&](Id id, const char* key, auto& state, bool enabled = true) {
        button(
            id, PropertyBody, {left, y, w, 28}, tr(key),
            [save, &state] {
                state = !state;
                save();
            },
            state, enabled);
        y += 33;
    };
    auto numeric = [&](Id id, const char* key, auto& field, double low, double high, int precision,
                       std::string unit = {}, bool enabled = true) {
        const bool diameter = id == 24610 || id == 24650;
        if (diameter && keys.size_locked(options.tool))
            enabled = false;
        const float field_width = precision == 2 ? 65.f : 56.f;
        const float unit_width = unit.empty() ? 0.f : 25.f;
        const float value_x = left + w - field_width - unit_width;
        const float label_width = value_x - left - 4;
        const auto name = tr(key);
        label(id, PropertyBody, {left, y, label_width, diameter ? 26.f : 25.f}, name, 12);
        auto accept = [this, id, &field, low, high, precision, diameter](double value) {
            if (diameter && keys.size_locked(options.tool))
                return;
            const auto steps = precision == 2 ? 100 : precision == 1 ? 10 : 1;
            auto accepted = std::round(std::clamp(value, low, high) * steps) / steps;
            field = static_cast<std::remove_reference_t<decltype(field)>>(accepted);
            sync_text(id + 2, number_text(accepted, precision));
            sync_value(id + 1, accepted);
            if (diameter)
                preview_brush_size();
            cursor_dirty = true;
        };
        Widget entry{
            id + 2, PropertyBody, Kind::TextField, {value_x, y, field_width, 25}, 0, number_text(field, precision)};
        entry.enabled = enabled;
        entry.accessible_name = name;
        entry.tip = name + "  " + number_text(low, precision) + " – " + number_text(high, precision) + " " + unit;
        entry.on_event = [this, accept, save, &field, precision, low, high](auto& s, Id control, const auto& e) {
            if (!s.contains(control) ||
                (e.type != ui::Input::Blur && !(e.type == ui::Input::KeyDown && e.key == ui::Key::Return)))
                return;
            auto text = s.get(control).text;
            const auto current = number_text(field, precision);
            if (current == text)
                return;
            double v{};
            std::istringstream stream(text);
            stream.imbue(std::locale::classic());
            if (!(stream >> v) || !stream.eof() || !std::isfinite(v) || v < low || v > high) {
                s.set_text(control, current);
                message(tr("correction.outside") + number_text(low, precision) + " – " + number_text(high, precision));
                return;
            }
            accept(v);
            save();
        };
        put(std::move(entry));
        if (!unit.empty())
            label(id + 3, PropertyBody, {left + w - unit_width, y, unit_width, 25}, unit, 11, ui::Align::Center);
        const auto driver = join_control(id);
        Widget slide{id + 1, PropertyBody, Kind::Slider, {left, y + 25, w - (driver || diameter ? 33.f : 0.f), 23}};
        slide.minimum = low;
        slide.maximum = high;
        slide.value = field;
        slide.enabled = enabled;
        slide.accessible_name = name;
        slide.on_event = [accept, save](auto& s, Id control, const auto& e) {
            if (e.type == ui::Input::Change) {
                accept(s.get(control).value);
                if (!s.captured())
                    save();
            }
            if (e.type == ui::Input::Up)
                save();
        };
        put(std::move(slide));
        if (diameter)
            put(size_lock_button(SizeLock, PropertyBody, {left + w - 30, y + 27, 30, 26}, keys.current(options.tool)));
        y += diameter ? 56 : 50;
        if (driver) {
            auto& pane = panels.layout.panels.at(panel);
            const auto key = 1u + unsigned(*driver);
            const auto open = pane.join_panel == key;
            const auto current = controls.find(*driver);
            const auto active = current != controls.end() && current->second.flags;
            icon(
                24746 + key, PropertyBody, {left + w - 29, y - 26, 29, 25}, Glyph::Sliders,
                name + " · " + tr("brush.dynamics"),
                [this, panel, key] {
                    auto& selected = panels.layout.panels.at(panel).join_panel;
                    selected = selected == key ? 0u : key;
                    rebuild = true;
                },
                active || open, enabled, 16);
            if (open) {
                auto model = std::make_shared<BrushEditor>();
                model->id = slot ? slot->id : std::string{};
                model->join = driver;
                model->input = pane.join_axis;
                model->driver = unsigned(brush::Channel::Size);
                if (current != controls.end())
                    model->style.control(brush::Channel::Size) = current->second;
                brush_fields(model, 2, false, w, y);
            }
        }
    };
    auto length = [&](Id id, const char* name, ToolSize size, bool enabled = true) {
        if (size.metric)
            numeric(id, name, *size.millimeters, size.step(), size.maximum(), size.step_mm < .1 ? 2 : 1, "mm", enabled);
        else
            numeric(id, name, *size.pixels, 1, size.maximum(), 0, "px", enabled);
    };
    const auto groupWidth = (w - 5) * .5f;
    size_units(options.tool, w, y);
    auto range = [&](auto& r) {
        constexpr std::array icons{Glyph::Pen, Glyph::Rectangle, Glyph::Polyline, Glyph::Lasso};
        constexpr std::array names{"correction.brush", "correction.rectangle", "correction.polygon",
                                   "correction.lasso"};
        auto kind = std::clamp(r.pen_type, 0, 3);
        label(24602, PropertyBody, {left, y, w, 22}, tr(names[kind]), 12);
        y += 22;
        for (int i = 0; i < 4; ++i)
            icon(
                24603 + i, PropertyBody, {left + w * i / 4, y, w / 4 - 2, 29}, icons[i], tr(names[i]),
                [&r, i, save, slot] {
                    r.pen_type = i;
                    if (slot)
                        slot->options.process.input = correction_forms[i];
                    save();
                },
                kind == i, true, 17);
        y += 35;
        if (kind == 0) {
            length(24610, "correction.range", tool_size(tool, options, keys));
            button(
                24607, PropertyBody, {left, y, groupWidth, 28}, tr("inspector.pressure"),
                [&r, save] {
                    r.pressure_on = !r.pressure_on;
                    save();
                },
                r.pressure_on, true, tr("correction.pressure"));
            button(
                24608, PropertyBody, {left + groupWidth + 5, y, groupWidth, 28}, tr("correction.sync"),
                [&r, save] {
                    r.sync_view_scale = !r.sync_view_scale;
                    save();
                },
                r.sync_view_scale, true, tr("correction.sync_hint"));
            y += 34;
        } else if (kind == 2) {
            label(24609, PropertyBody, {left, y, w, 22}, tr("correction.polygon_hint"), 11);
            y += 26;
        }
    };
    if (tool == Tool::Join) {
        auto& j = joint;
        range(j.range);
        property_key("correctJoin", true, tr("correction.fit_hint"));
        check(24691, "correction.fit", j.correct_join);
        if (j.correct_join) {
            property_key("joinScope", true, tr("correction.scope_hint"));
            label(24751, PropertyBody, {left, y, w, 21}, tr("correction.scope"), 12);
            y += 22;
            dropdown(24752, PropertyBody, {left, y, w, 30},
                     {tr("correction.scope_visible"), tr("correction.scope_layer"), tr("correction.scope_selected"),
                      tr("correction.scope_reference"), tr("correction.scope_group"), tr("correction.scope_current")},
                     int(j.scope), [&j, save](auto n) {
                         j.scope = JoinScope(n);
                         save();
                     });
            y += 36;
            property_key("joinGap", true, tr("correction.gap"));
            length(24616, "correction.gap", {&j.gap_px, &j.gap_mm, metric, 100, 10});
            property_key("correctionDistance", true, tr("correction.distance_hint"));
            length(24692, "correction.distance", {&j.correction_px, &j.correction_mm, metric, 512, 50, .01});
            property_key("endpointWeight", true, tr("correction.weight_hint"));
            numeric(24696, "correction.weight", j.endpoint_weight, 1, 32, 1);
            check(24664, "vectorEdit.different", j.allow_different);
        } else {
            check(24663, "vectorEdit.pairs", j.pair_endpoints);
        }
        if (!j.correct_join && j.pair_endpoints) {
            length(24616, "correction.gap", {&j.gap_px, &j.gap_mm, metric, 100, 10});
            check(24664, "vectorEdit.different", j.allow_different);
            check(24629, "vectorEdit.after", j.smooth_line);
            if (j.smooth_line) {
                numeric(24665, "correction.strength", j.simplify_level, 1, 100, 0);
                check(24669, "correction.corners", j.simplify_corner);
                check(24670, "correction.whole", j.simplify_whole);
            }
        } else if (!j.correct_join) {
            check(24614, "correction.gather", j.gather_vector_edge);
            length(24616, "correction.gap", {&j.gap_px, &j.gap_mm, metric, 50, 5, .1}, !j.gather_vector_edge);
            length(24620, "correction.connector", {&j.line_width_px, &j.line_width_mm, metric, 20, 2},
                   !j.gather_vector_edge);
            check(24624, "correction.width", j.smooth_vector_width);
            length(24625, "correction.reach", {&j.smooth_dist_px, &j.smooth_dist_mm, metric, 50, 5},
                   j.smooth_vector_width);
            check(24629, "correction.smooth", j.smooth_line);
        }
    } else if (tool == Tool::Smooth) {
        auto& v = smooth;
        range(v);
        const bool simplify = !slot || slot->options.process.parameters.simplify;
        numeric(24630, "correction.strength", v.smooth_level, 1, 100, 0, {}, simplify);
        check(24634, "correction.corners", v.smooth_corner, simplify);
        check(24635, "correction.whole", v.whole_line, simplify);
    } else if (tool == Tool::Width) {
        auto& v = width;
        range(v.range);
        dropdown(
            176, PropertyBody, {left, y, w, 30},
            {tr("width.thicken"), tr("width.thin"), tr("width.grow"), tr("width.shrink"), tr("inspector.target_width")},
            v.type, [&width, save](auto n) {
                width.type = int(n);
                save();
            });
        y += 36;
        switch (v.type) {
        case 0:
            length(24640, "correction.amount", {&v.add_px, &v.add_mm, metric, 20, 2, .01});
            break;
        case 1:
            length(24640, "correction.amount", {&v.sub_px, &v.sub_mm, metric, 20, 2, .01});
            break;
        case 2:
            numeric(24640, "correction.factor", v.mult, 1, 5, 2, "×");
            break;
        case 3:
            numeric(24640, "correction.factor", v.div, .1, 1, 2, "×");
            break;
        case 4:
            length(24640, "inspector.target_width", {&v.const_px, &v.const_mm, metric, 100, 10});
            break;
        }
        if (v.type == 1)
            check(24671, "vectorEdit.keep", v.keep_core);
        check(180, "correction.whole", v.whole_line);
        if (!v.whole_line) {
            label(24672, PropertyBody, {left, y, w, 23}, tr("vectorEdit.nodes"), 12);
            y += 23;
            dropdown(
                24673, PropertyBody, {left, y, w, 31},
                {tr("vectorEdit.original"), tr("vectorEdit.existing"), tr("vectorEdit.extra")}, std::size_t(v.sampling),
                [&width, save](auto n) {
                    width.sampling = LineVolumeSettings::Sampling(n);
                    save();
                },
                true);
            y += 36;
            if (v.sampling == LineVolumeSettings::Sampling::Transition) {
                if (metric)
                    numeric(24674, "vectorEdit.transition", v.transition_mm, 0, 260, 2, "mm");
                else
                    numeric(24674, "vectorEdit.transition", v.transition_px, 0, 4096, 0, "px");
            }
        }
    } else {
        auto& v = push;
        dropdown(175, PropertyBody, {left, y, w, 31},
                 {tr("inspector.fix_both_ends"), tr("inspector.fix_far_end"), tr("inspector.free_endpoints"),
                  tr("inspector.move_whole_line")},
                 std::size_t(v.mode), [&push, save](auto n) {
                     push.mode = LinePushMode(n);
                     save();
                 });
        y += 37;
        length(24650, "correction.radius", tool_size(tool, options, keys));
        check(24678, "correction.sync", v.sync_view_scale);
        button(
            24679, PropertyBody, {left, y, w, 29}, tr("vectorEdit.pinch"),
            [&push, save] {
                push.pinch_level = push.pinch_level ? 0 : 10;
                save();
            },
            v.pinch_level != 0, v.mode != LinePushMode::Translate);
        y += 35;
        if (!v.pinch_level || v.mode == LinePushMode::Translate)
            numeric(24654, "correction.push", v.power, 1, 20, 0, {}, v.mode != LinePushMode::Translate);
        else {
            numeric(24680, "vectorEdit.pinchLevel", v.pinch_level, 1, 100, 0);
            check(24684, "vectorEdit.pressure", v.pressure);
            check(24685, "vectorEdit.insert", v.add_vertex);
            check(24686, "vectorEdit.connect", v.connect, v.mode != LinePushMode::FixedEnds);
        }
    }
    button(24660, PropertyBody, {left, y, w, 29}, tr("correction.reset"),
           [this, tool, save, slot, panel, &joint, &controls, &smooth, &width, &push] {
               if (tool == Tool::Join) {
                   joint = {};
                   controls.clear();
                   if (slot && slot->id == "native/join/smart") {
                       StrokeOptions seed;
                       const auto factory = InputProfile::read({}, seed);
                       if (auto* initial = factory.slot(slot->id)) {
                           joint = initial->options.joint;
                           controls = initial->options.join_controls;
                           slot->size_metric = initial->size_metric;
                       }
                   }
                   panels.layout.panels.at(panel).join_panel = 0;
               }
               if (tool == Tool::Smooth)
                   smooth = {};
               if (tool == Tool::Width)
                   width = {};
               if (tool == Tool::Push)
                   push = {};
               if (slot && tool != Tool::Push)
                   slot->options.process.input = Form::Brush;
               save();
           });
    y += 35;
}
}  // namespace retas::studio
