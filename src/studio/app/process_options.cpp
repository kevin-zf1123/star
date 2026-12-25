#include "app.hpp"
#include "eraser_options.hpp"
#include "tool_palette.hpp"
#include "../../tools/process_geometry.hpp"
#include "../render/warp_gpu.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
namespace retas::studio {
namespace {
// A recipe chooses an algorithm and initial values. Several legacy IDs only
// differ in the initial reference scope or gesture and share one operation.
Output operation(Output out) {
    if (out == Output::FillAll)
        return Output::Fill;
    if (out == Output::SelectAll)
        return Output::Select;
    // Named erasers retain their shortcuts and defaults. Pressure, tip,
    // vector cutting method and reach are options of the same operation.
    if (out == Output::ToIntersection || out == Output::EraseAll || out == Output::HardErase ||
        out == Output::SoftErase)
        return Output::Erase;
    return out;
}
const char* family_name(const ToolRecipe& entry) {
    if (entry.output == Output::PickPlane)
        return "studioTools.pickPlane";
    if (entry.output == Output::EraseClosed)
        return "shelf.erase";
    using enum Tool;
    switch (entry.tool) {
    case Pen:
    case Ink:
    case Brush:
    case Pencil:
    case Dot:
        return "shelf.draw";
    case Eraser:
        return "shelf.erase";
    case FillRegion:
    case Dust:
    case Bucket:
        return "shelf.fill";
    case SelectRegion:
    case Wand:
    case Trace:
    case Rectangle:
    case SelectLine:
        return "shelf.select";
    case Liquify:
        return "studioTools.liquify";
    case Mix:
        return "studioTools.mix";
    case Gradient:
        return "studioTools.gradient";
    case Ruler:
        return "shelf.ruler";
    case Redraw:
    case Width:
    case Smooth:
    case Push:
    case Inspect:
    case Join:
        return "shelf.correction";
    case Shape:
    case Line:
    case Curve:
    case Polyline:
    case Figure:
    case Comic:
    case Effects:
        return "studioTools.figures";
    case Move:
    case LightMove:
    case Transform:
    case Object:
        return "shelf.move";
    case Rotate:
    case Zoom:
    case Hand:
        return "shelf.view";
    case Dropper:
    case LayerPick:
        return "shelf.pick";
    case Text:
        return "key_manager.text";
    case Clone:
        return "studioTools.clone";
    }
    return "shelf.other";
}
std::string operation_name(const ToolRecipe& entry) {
    switch (operation(entry.output)) {
    case Output::Erase:
        return tr("studioTools.output.erase");
    case Output::Select:
        return tr("studioTools.method.select");
    case Output::Outline:
        return tr("studioTools.method.outline");
    case Output::Fill:
        return tr("studioTools.method.fill");
    case Output::Pixel:
        return tr("studioTools.method.pixel");
    case Output::Enclose:
        return tr("studioTools.method.enclose");
    case Output::Underpaint:
        return tr("studioTools.method.underpaint");
    case Output::Balloon:
        return tr("studioTools.method.balloon");
    case Output::Clean:
        return tr("studioTools.method.clean");
    case Output::Frame:
        return tr("studioTools.method.frame");
    default:
        return display_title(entry.title);
    }
}
std::vector<const ToolRecipe*> routing_outputs(const ToolRecipe* original, const ToolRecipe* current) {
    std::vector<const ToolRecipe*> outputs;
    if (original && original->output == Output::NativeTool && !line_correction(original->tool))
        outputs.push_back(original);
    // Each line correction owns different settings, although all four
    // dispatch to the original vector engine.
    for (Tool t : {Tool::Width, Tool::Join, Tool::Smooth, Tool::Push})
        outputs.push_back(native_output(t));
    for (auto list : {direct_outputs(), recipes(), view_outputs()})
        for (const auto& item : list) {
            auto existing =
                std::ranges::find(outputs, operation(item.output), [](auto* i) { return operation(i->output); });
            if (existing == outputs.end())
                outputs.push_back(&item);
            else if (&item == current || (&item == original && (*existing) != current))
                *existing = &item;
        }
    return outputs;
}
}  // namespace
std::vector<OutputChoice> creation_outputs(const ToolRecipe* selected) {
    auto methods = routing_outputs(nullptr, selected);
    for (unsigned i = 0; i <= unsigned(Tool::Last); ++i)
        if (auto* r = native_output(Tool(i)); r && r->output == Output::NativeTool && !line_correction(r->tool))
            methods.push_back(r);
    std::vector<OutputChoice> choices;
    for (auto* r : methods)
        choices.push_back({r, tr(family_name(*r)), operation_name(*r)});
    return choices;
}
std::string form_title(const ToolRecipe& current, Form item) {
    if (item == Form::Drag && (current.tool == Tool::Inspect || current.tool == Tool::SelectLine))
        return tr("pointEntry.release");
    if (item == Form::Line && (current.output == Output::GuideOval || current.output == Output::Concentric))
        return tr("pointEntry.compass");
    if (item == Form::Box && current.output == Output::PlaceText)
        return tr("pointEntry.textBox");
    return tr(input_name(item));
}
ProcessSettings App::process_for(Tool tool) const {
    const auto* current = keys.slot(contact_subtool);
    if (!current || current->target() != tool)
        current = keys.slot(keys.current(tool));
    if (!current || !current->output())
        return {};
    auto process = current->options.process;
    if (tool == Tool::SelectRegion)
        process.combine = keys.selection_mode(tool, process.combine, selection_contact_action);
    if (project.active_id())
        process.working_dpi = owner_dpi();
    if (current->size_metric.value_or(options.physical_width) && project.active_id() && process.diameter > 0) {
        const double px = process.millimeters * owner_dpi() / 25.4;
        if (std::isfinite(px))
            process.diameter = int(std::clamp(std::round(px), 1., double(INT_MAX)));
    }
    if (tool == Tool::Ruler) {
        auto& v = process.parameters;
        if (process.output == Output::Concentric) {
            v.aspect = v.ruler_aspect;
            v.aspect_mode = 0;
            v.width_rate = v.ruler_width;
            v.height_rate = v.ruler_height;
            v.rotate_after = v.turn_ruler;
        }
        if (curved_ruler(process.output))
            v.curve_kind = v.special_curve;
        if (v.snap_angle) {
            v.lock_angle = true;
            v.angle_step = v.ruler_step;
        }
    }
    if (tool == Tool::Effects && process.output == Output::Speed && process.parameters.speed_ruler) {
        auto guide = guides.find(project.active_id());
        if (guide != guides.end() && guide->second.enabled && ruler_visible(guide->second) &&
            guide->second.kind == Output::Parallel && guide->second.points.size() >= 2) {
            auto a = guide->second.points.front(), b = guide->second.points.back();
            process.parameters.speed_angle = -std::atan2(b.y - a.y, b.x - a.x) * 180. / std::numbers::pi;
        }
    }
    return process;
}

Tool App::routing_controls(Tool family, float w, float& y, ui::Id draft_parent) {
    using ui::Id;
    const bool draft = draft_parent != 0;
    const auto host = draft ? draft_parent : PropertyBody;
    const auto base = draft ? 25810u : 25510u;
    auto& profile = draft ? key_editor->profile : keys;
    auto& live = draft ? key_editor->tool_options : options;
    const auto key = draft ? key_editor->editing_subtool : std::string(profile.current(family));
    const auto* slot = profile.slot(key);
    const auto* original = slot ? slot->original() : native_output(family);
    if (!original || (!slot && family == Tool::Ink))
        return family;
    const auto* current = slot ? slot->output() : original;
    auto form = slot ? slot->options.process.input : original->input;
    if (!slot && current->output == Output::NativeTool)
        form = profile.native_input(family, form, live);
    auto outputs = routing_outputs(original, current);
    auto choice = [&](Id id, const char* title, std::vector<std::string> items, std::size_t n, auto fn) {
        const auto side = std::min(w * .34f, 83.f);
        label(id + 20, host, {13, y, side - 3, 30}, tr(title), 12);
        ui::Widget control{id, host, ui::Kind::Dropdown, {12 + side, y, w - side, 30}};
        control.accessible_name = tr(title);
        control.flip_choices = true;
        control.items = std::move(items);
        control.value = double(n);
        control.on_event = [fn = std::move(fn)](auto& scene, Id widget, const auto& e) {
            if (e.type == ui::Input::Change)
                fn(std::size_t(scene.get(widget).value));
        };
        put(std::move(control));
        y += 35;
    };
    auto set = [this, key, family, draft](const ToolRecipe* output, Form form, bool restore = false) {
        if (gesture || helper_drag || (draft && !key_editor))
            return;
        auto& profile = draft ? key_editor->profile : keys;
        auto& live = draft ? key_editor->tool_options : options;
        if (draft ? key_editor->editing_subtool != key : profile.current(family) != key)
            return;
        auto* slot = key.empty() ? profile.ensure_slot(family, live) : profile.edit_slot(key);
        if (!slot || slot->tool != family)
            return;
        if (!draft)
            profile.store_tools(live);
        if (output->output == Output::NativeTool) {
            output = native_alternate(output->tool, form);
            if (!output)
                return;
        }
        const bool first = slot->output() != output && !slot->stored.contains(output->id);
        if (first && line_correction(output->tool))
            profile.init_correction(*slot, output->tool, live);
        if (restore)
            slot->restore_output();
        else
            slot->configure(*output, form);
        if (first && output->tool == Tool::SelectRegion &&
            (family == Tool::Rectangle || family == Tool::Wand || family == Tool::Trace)) {
            auto& p = slot->options.process;
            p.combine = profile.wand.create_type;
            p.tolerance = profile.wand.color_margin;
            p.gap = profile.wand.close_gap_on ? profile.wand.close_gap_px : 0;
            p.diameter = profile.trace.width_px;
            p.millimeters = profile.trace.width_mm;
            p.pressure = profile.trace.pressure_on;
        }
        if (first && output->tool == Tool::Figure &&
            (family == Tool::Line || family == Tool::Curve || family == Tool::Shape || family == Tool::Polyline)) {
            slot->options.process.diameter = profile.line.pen_width_px;
            slot->options.process.millimeters = profile.line.pen_width_mm;
        }
        if (output->tool == Tool::Ink && !slot->owns_tip() && slot->material.empty()) {
            if (auto* source = profile.slot(profile.current(Tool::Ink)); source && source->options.ink_style)
                slot->bind_material(*source);
        }
        if (draft) {
            key_editor->editing_subtool = slot->id;
            key_editor->edited_slots.insert(slot->id);
            key_editor->dirty = true;
        } else {
            cancel_helpers();
            profile.project(slot->id, live);
        }
        rebuild = true;
    };
    struct Family {
        std::string_view name;
        std::vector<const ToolRecipe*> modes;
    };
    std::vector<Family> families;
    std::size_t which = 0;
    for (auto* method : outputs) {
        const auto name = std::string_view(family_name(*method));
        auto group = std::ranges::find(families, name, &Family::name);
        if (group == families.end()) {
            families.push_back({name, {}});
            group = std::prev(families.end());
        }
        if (method == current)
            which = std::size_t(group - families.begin());
        group->modes.push_back(method);
    }
    auto route = [this, key, set, form, draft](const ToolRecipe* out) {
        if (!out || (draft && !key_editor))
            return;
        auto* item = (draft ? key_editor->profile : keys).slot(key);
        auto next = out->output == Output::Bezier ? Form::Cubic : form;
        if (item)
            if (auto i = item->stored.find(out->id); i != item->stored.end())
                next = i->second.input;
        if (!accepts_input(*out, next)) {
            next = out->input;
            if (draft)
                key_editor->hint = tr("studioTools.match");
            else
                message(tr("studioTools.match"));
        }
        set(out, next);
    };
    std::vector<std::string> names;
    std::vector<const ToolRecipe*> defaults;
    const auto category = families.at(which).name;
    for (auto& family : families) {
        names.push_back(tr(family.name));
        const auto* first = family.modes.front();
        if (family.name == category)
            first = current;
        else if (slot) {
            // Prefer this slot's own last configuration to a catalogue
            // default, including imported closed-region fills.
            if (auto* initial = slot->registered(); initial && family_name(*initial) == family.name)
                first = initial;
            else
                for (auto* method : family.modes)
                    if (slot->stored.contains(method->id)) {
                        first = method;
                        break;
                    }
        }
        defaults.push_back(first);
    }
    choice(base, "studioTools.output", std::move(names), which, [route, defaults = std::move(defaults)](auto n) {
        if (n < defaults.size())
            route(defaults[n]);
    });
    auto modes = std::move(families.at(which).modes);
    if (modes.size() > 1) {
        names.clear();
        auto selected = std::size_t{};
        for (auto* output : modes) {
            if (output == current)
                selected = names.size();
            names.push_back(operation_name(*output));
        }
        auto label = category == "shelf.fill"     ? "shelf.fillMode"
                     : category == "shelf.draw"   ? "shelf.tip"
                     : category == "shelf.select" ? "shelf.selectionMode"
                                                  : "shelf.variant";
        choice(draft ? 26671 : 26670, label, std::move(names), selected, [route, modes = std::move(modes)](auto n) {
            if (n < modes.size())
                route(modes[n]);
        });
    }
    auto inputs = compatible_inputs(*current);
    names.clear();
    std::size_t chosen = 0;
    for (auto item : inputs) {
        if (item == form)
            chosen = names.size();
        names.push_back(form_title(*current, item));
    }
    choice(base + 1, "studioTools.source", std::move(names), chosen, [set, current, inputs](std::size_t n) {
        if (n < inputs.size())
            set(current, inputs[n]);
    });
    if (placed_gesture(current->tool, form)) {
        const auto enabled = !slot || slot->options.process.point_input;
        button(
            draft ? 25981 : 25980, host, {12, y, w, 30}, tr("pointEntry.point"),
            [this, draft, key, family, enabled] {
                if (helper_drag || gesture || (draft && !key_editor))
                    return;
                auto& profile = draft ? key_editor->profile : keys;
                if (draft ? key_editor->editing_subtool != key : profile.current(family) != key)
                    return;
                auto* selected = key.empty() ? profile.ensure_slot(family, draft ? key_editor->tool_options : options)
                                             : profile.edit_slot(key);
                if (!selected)
                    return;
                selected->options.process.point_input = !enabled;
                if (draft) {
                    key_editor->editing_subtool = selected->id;
                    key_editor->edited_slots.insert(selected->id);
                    key_editor->dirty = true;
                } else {
                    cancel_helpers();
                    queue_input_settings();
                }
                rebuild = true;
            },
            enabled, true, tr("pointEntry.mode"));
        y += 35;
    }
    const auto initial = slot ? slot->registered() : original;
    const auto initial_form = slot ? slot->initial_form() : original->input;
    const auto changed =
        initial != current || form != initial_form ||
        (slot && placed_gesture(current->tool, form) && slot->registered_points != slot->options.process.point_input);
    if (draft || changed) {
        button(
            base + 2, host, {12, y, w, 30}, tr("studioTools.restore"),
            [initial, initial_form, set] { set(initial, initial_form, true); }, false, changed);
        y += 35;
    }
    return current->tool;
}

void App::process_options(Tool group, float w, float& y) {
    using ui::Id;
    const auto key = std::string(keys.current(group));
    auto* slot = keys.slot(key);
    if (!slot)
        return;
    const auto tool = slot->target();
    auto cfg = slot->options.process;
    const auto route = cfg.output;
    const auto form = cfg.input;
    const bool region = tool == Tool::SelectRegion || tool == Tool::FillRegion;
    const bool figure = tool == Tool::Figure || tool == Tool::Effects || tool == Tool::Comic;
    const bool brush = form == Form::Brush;
    const bool detailed_pen = outline_pen(tool, route);
    const bool painting = tool == Tool::Dot || tool == Tool::FillRegion || tool == Tool::Gradient || figure;
    Id counter = 25400;
    auto row = [&](const char* name, std::string value) {
        const auto side = std::min(w * .46f, 102.f);
        label(counter++, PropertyBody, {13, y, side, 24}, tr(name), 12);
        label(counter++, PropertyBody, {13 + side, y, w - side - 2, 24}, std::move(value), 12, ui::Align::Right);
        y += 25;
    };
    auto toggle = [&](const char* title, bool ProcessSettings::* field) {
        property_key(title);
        button(
            counter++, PropertyBody, {12, y, w, 31}, tr(title),
            [this, key, field] {
                if (auto s = keys.edit_slot(key)) {
                    auto& value = s->options.process.*field;
                    value = !value;
                    queue_input_settings();
                    rebuild = true;
                }
            },
            cfg.*field);
        y += 36;
    };
    auto number = [&](const char* title, unsigned ProcessSettings::* field, unsigned lo, unsigned hi,
                      bool percent = false) {
        property_key(title);
        const auto id = counter++;
        auto text = [label = tr(title), percent](unsigned n) {
            return label + "    " + std::to_string(n) + (percent ? "%" : "");
        };
        label(id, PropertyBody, {13, y, w - 4, 22}, text(cfg.*field), 13);
        slider(counter++, PropertyBody, {12, y + 21, w, 24}, lo, hi, cfg.*field,
               [this, id, key, field, text](double n) {
                   if (auto s = keys.edit_slot(key)) {
                       s->options.process.*field = unsigned(std::lround(n));
                       if (scene().contains(id))
                           scene().set_text(id, text(s->options.process.*field));
                       rebuild = true;
                   }
               });
        y += 49;
    };
    if (cfg.area != AreaRule::Direct)
        property_group("shelf.closed");
    if (cfg.area != AreaRule::Direct)
        row("studioTools.range",
            tr(cfg.area == AreaRule::Enclosed ? "studioTools.fillRegion.closed" : "studioTools.fillRegion.dust"));
    y += 6;
    if (tool == Tool::Gradient || contours(route)) {
        property_group("studioTools.gradient");
        gradient_options(key, w, y);
    }
    property_group("shelf.render");
    if (tool == Tool::Ink) {
        std::vector<std::string> names, materials;
        auto index = std::size_t{};
        auto selected = slot->material.empty() ? keys.current(Tool::Ink) : std::string_view(slot->material);
        if (auto* source = keys.slot(selected); !source || !source->options.ink_style) {
            names.push_back(tr("brush.no_preset"));
            materials.emplace_back();
        }
        for (auto& item : keys.subtools)
            if (item.owns_tip() && item.options.ink_style) {
                if (item.id == selected)
                    index = names.size();
                names.push_back(display_title(item.title));
                materials.push_back(item.id);
            }
        label(25563, PropertyBody, {13, y, w - 4, 22}, tr("studioTools.boundBrush"), 13);
        y += 24;
        dropdown(
            25564, PropertyBody, {12, y, w, 32}, std::move(names), index,
            [this, key, materials](auto n) {
                if (auto* slot = keys.edit_slot(key))
                    if (auto* material = keys.slot(materials.at(n)))
                        slot->bind_material(*material);
                rebuild = true;
            },
            true);
        y += 38;
        if (!slot->material.empty() && slot->options.ink_style) {
            auto scale = paper.empty() ? 1. : double(paper.w) / project.active().document->data.base.width();
            auto width = brush_width(group, scale);
            auto text = [label = tr("studioTools.radius")](double px) {
                return label + "   " + std::to_string(int(std::lround(px))) + " px";
            };
            label(25491, PropertyBody, {13, y, w, 22}, text(width), 13);
            size_slider(25492, {12, y + 21, w, 25}, .1, std::max(2048., width), width,
                   [this, group, scale, text](double px) {
                       set_brush_width(group, px, scale);
                       sync_text(25491, text(brush_width(group, scale)));
                       rebuild = true;
                   });
            y += 50;
            if (slot->material_size > 0 && !slot->size_locked) {
                button(25565, PropertyBody, {12, y, w, 31}, tr("studioTools.resetSize"), [this, key] {
                    if (auto* s = keys.edit_slot(key))
                        if (auto* source = keys.slot(s->material); source && source->options.ink_style) {
                            s->material_size = 0;
                            s->bind_material(*source);
                            cursor_dirty = rebuild = true;
                        }
                });
                y += 36;
            }
        }
    }
    if (!detailed_pen && tool != Tool::Ink &&
        ((brush && tool != Tool::Ruler) || (region && (form == Form::Line || curve_input(form))) ||
         follows_trace(tool) || figure || route == Output::PickPlane)) {
        size_units(group, w, y);
        property_key("studioTools.radius");
        const bool metric = slot->size_metric.value_or(options.physical_width);
        auto title = tr("studioTools.radius") + "    ";
        auto width = [metric](ProcessSettings& p) { return ToolSize{&p.diameter, &p.millimeters, metric, 2048, 260}; };
        auto change = [this, key, width, title](double n, int direction = 0) {
            if (auto* item = keys.edit_slot(key); item && !item->size_locked) {
                auto size = width(item->options.process);
                size.set(direction ? next_width(size, direction > 0) : n);
                queue_input_settings();
                preview_brush_size();
                sync_text(25491, title + size.text());
                sync_value(25492, size.value());
                cursor_dirty = true;
            }
        };
        auto size = width(cfg);
        label(25491, PropertyBody, {13, y, std::max(1.f, w - 68), 26}, title + size.text(), 13);
        button(25495, PropertyBody, {w - 52, y, 30, 24}, "−", [change] { change(0, -1); }, false, !slot->size_locked);
        button(25496, PropertyBody, {w - 20, y, 30, 24}, "+", [change] { change(0, 1); }, false, !slot->size_locked);
        size_slider(25492, {12, y + 25, w, 25}, size.step(), size.maximum(), size.value(),
                    [change](double n) { change(n); });
        y += 56;
    }
    if (tool == Tool::Pen || tool == Tool::Brush || tool == Tool::Eraser || route == Output::RedrawWidth)
        toggle("studioTools.pressure", &ProcessSettings::pressure);
    if (tool == Tool::Eraser)
        eraser_controls(*this, *slot, w, y);
    if (tool == Tool::Mix || tool == Tool::Liquify) {
        number("studioTools.power", &ProcessSettings::strength, 0, 100, true);
        number("studioTools.hardness", &ProcessSettings::hardness, 0, 100, true);
        toggle("studioTools.pressure", &ProcessSettings::pressure);
    }
    if (tool == Tool::Liquify) {
        dropdown(25481, PropertyBody, {12, y, w, 32},
                 {tr("studioTools.current"), tr("studioTools.currentLayer"), tr("area.checked"),
                  tr("studioTools.allEditable")},
                 !checked_art().empty() && cfg.scope != 3 ? 2 : cfg.scope, [this, key](auto n) {
                     if (n < 2)
                         reset_art_checks();
                     if (auto s = keys.edit_slot(key))
                         s->options.process.scope = unsigned(n);
                     rebuild = true;
                 });
        y += 37;
        dropdown(25479, PropertyBody, {12, y, w, 32}, {tr("area.inside"), tr("area.full")}, cfg.whole_canvas,
                 [this, key](auto n) {
                     if (auto s = keys.edit_slot(key))
                         s->options.process.whole_canvas = bool(n);
                 });
        y += 37;
        dropdown(25482, PropertyBody, {12, y, w, 32},
                 {tr("studioTools.grid1"), tr("studioTools.grid2"), tr("studioTools.grid4")},
                 cfg.detail == 1   ? 0
                 : cfg.detail == 2 ? 1
                                   : 2,
                 [this, key](auto n) {
                     if (auto s = keys.edit_slot(key))
                         s->options.process.detail = 1u << n;
                 });
        y += 37;
        toggle("studioTools.dragged", &ProcessSettings::dragged_only);
        toggle("studioTools.aa", &ProcessSettings::anti_alias);
        if (WarpSampler::available() && cfg.anti_alias && !cfg.dragged_only) {
            dropdown(25548, PropertyBody, {12, y, w, 32},
                     {tr("studioTools.adaptive"), tr("studioTools.gpu"), tr("studioTools.cpu")},
                     !cfg.gpu        ? 2
                     : cfg.automatic ? 0
                                     : 1,
                     [this, key](auto n) {
                         if (auto* s = keys.edit_slot(key)) {
                             s->options.process.gpu = n != 2;
                             s->options.process.automatic = n == 0;
                             if (n != 2)
                                 strokes.warm_liquify();
                         }
                     });
            y += 37;
        }
        toggle("studioTools.threads", &ProcessSettings::parallel);
    }
    if (tool == Tool::Clone) {
        property_group("detail.group.stamp");
        property_key("studioTools.stampAdjust");
        button(
            25488, PropertyBody, {12, y, w, 32}, tr("studioTools.stampAdjust"),
            [this, key] {
                if (auto* item = keys.edit_slot(key)) {
                    const bool aligned = item->options.process.output == Output::Clone;
                    auto* target = recipe(aligned ? "studio/clone/fixed" : "studio/clone/aligned");
                    const auto cfg = item->options.process;
                    item->configure(*target, cfg.input);
                    item->options.process = cfg;
                    item->options.process.output = target->output;
                    clone_anchors.erase(project.active_id());
                    queue_input_settings();
                    rebuild = true;
                }
            },
            cfg.output == Output::Clone);
        y += 37;
        property_key("studioTools.stampSet", true, "studioTools.stampHelp");
        button(
            25487, PropertyBody, {12, y, w, 32}, tr("studioTools.stampSet"),
            [this, key] {
                if (auto* item = keys.edit_slot(key)) {
                    auto& choose = item->options.process.use_copy_source;
                    choose = !choose;
                    if (choose)
                        message(tr("studioTools.pickSource"));
                    queue_input_settings();
                    rebuild = true;
                }
            },
            cfg.use_copy_source);
        y += 37;
        number("studioTools.hardness", &ProcessSettings::hardness, 0, 100, true);
        toggle("studioTools.aa", &ProcessSettings::anti_alias);
    }
    if (tool == Tool::SelectRegion) {
        property_group("detail.group.selection");
        property_key("selection.combine");
        dropdown(25483, PropertyBody, {12, y, w, 31},
                 {tr("selection.replace"), tr("selection.add"), tr("selection.subtract"), tr("selection.intersect")},
                 cfg.combine, [this, key](auto n) {
                     if (auto s = keys.edit_slot(key))
                         s->options.process.combine = unsigned(n);
                     queue_input_settings();
                 });
        y += 36;
    }
    if (tool == Tool::SelectRegion && form != Form::Brush)
        toggle("studioTools.shiftImage", &ProcessSettings::select_move);
    if (region && (form == Form::Flood || cfg.area != AreaRule::Direct || cfg.snap_lines || contours(route))) {
        property_group("shelf.refs");
        toggle("studioTools.layer", &ProcessSettings::all_layers);
        if (cfg.all_layers) {
            dropdown(25540, PropertyBody, {12, y, w, 32},
                     {tr("studioTools.allSources"), tr("studioTools.references"), tr("studioTools.checked"),
                      tr("studioTools.group")},
                     unsigned(cfg.source), [this, key](auto n) {
                         if (auto s = keys.edit_slot(key))
                             s->options.process.source = FillSource(n);
                         rebuild = true;
                     });
            y += 36;
            toggle("studioTools.omitSelf", &ProcessSettings::omit_self);
            toggle("studioTools.omitLocked", &ProcessSettings::omit_locked);
            toggle("studioTools.omitDraft", &ProcessSettings::omit_draft);
            toggle("studioTools.omitPaper", &ProcessSettings::omit_paper);
            toggle("studioTools.omitText", &ProcessSettings::omit_text);
            toggle("studioTools.omitBalloon", &ProcessSettings::omit_balloons);
            if (cfg.area != AreaRule::Particles) {
                toggle("brush.centerLimit", &ProcessSettings::centerline);
                if (cfg.centerline)
                    toggle("studioTools.includeCenter", &ProcessSettings::include_centerline);
            }
        }
        property_group(cfg.area == AreaRule::Enclosed ? "shelf.closed" : "detail.group.flood");
        if (cfg.area == AreaRule::Enclosed) {
            label(25541, PropertyBody, {13, y, w - 4, 22}, tr("studioTools.target"), 13);
            y += 24;
            std::vector<std::string> names;
            for (int i = 0; i < 10; ++i)
                names.push_back(tr("studioTools.target." + std::to_string(i)));
            dropdown(25542, PropertyBody, {12, y, w, 32}, names, unsigned(cfg.closed), [this, key](auto n) {
                if (auto s = keys.edit_slot(key))
                    s->options.process.closed = ClosedTarget(n);
                rebuild = true;
            });
            y += 36;
            toggle("studioTools.border", &ProcessSettings::image_border);
        }
        if (cfg.area != AreaRule::Particles && (form == Form::Flood || cfg.area == AreaRule::Enclosed))
            area_adjustments(*slot, w, y);
    }
    const auto choose = [&](const char* title, std::vector<std::string> names, unsigned ProcessSettings::* field) {
        property_key(title);
        label(counter++, PropertyBody, {13, y, w - 3, 22}, tr(title), 13);
        dropdown(counter++, PropertyBody, {12, y + 22, w, 30}, std::move(names), cfg.*field,
                 [this, key, field](auto n) {
                     if (auto* item = keys.edit_slot(key)) {
                         item->options.process.*field = unsigned(n);
                         queue_input_settings();
                         rebuild = true;
                     }
                 });
        y += 57;
    };
    if (form == Form::Lasso && region) {
        property_group("detail.group.lasso");
        choose("studioTools.lassoInput", {tr("studioTools.singlePath"), tr("studioTools.multiplePath")},
               &ProcessSettings::lasso_mode);
        toggle("studioTools.snapLasso", &ProcessSettings::snap_lines);
        if (cfg.snap_lines) {
            property_key("studioTools.snapRadius");
            const auto id = counter++;
            auto text = [title = tr("studioTools.snapRadius")](double v) {
                return title + "    " + std::to_string(std::lround(v)) + " px";
            };
            label(id, PropertyBody, {13, y, w - 4, 22}, text(cfg.snap_radius), 13);
            slider(counter++, PropertyBody, {12, y + 21, w, 24}, 1, std::max(500., cfg.snap_radius), cfg.snap_radius,
                   [this, key, id, text](double n) {
                       if (auto* item = keys.edit_slot(key)) {
                           item->options.process.snap_radius = std::round(n);
                           sync_text(id, text(n));
                           queue_input_settings();
                       }
                   });
            y += 50;
            toggle("studioTools.snapCenter", &ProcessSettings::snap_centers);
            choose("studioTools.snapWhen",
                   {tr("studioTools.allInput"), tr("studioTools.freehandOnly"), tr("studioTools.polylineOnly")},
                   &ProcessSettings::snap_off);
        }
    }
    if (!detailed_pen && (form == Form::Lasso || brush) &&
        (region || figure || tool == Tool::Ruler || tool == Tool::Clone || tool == Tool::Redraw)) {
        property_group("detail.group.stabilize");
        number("brush.stabilization", &ProcessSettings::stabilization, 0, std::max(100u, cfg.stabilization));
        toggle("brush.speed_control", &ProcessSettings::stabilize_speed);
        if (cfg.stabilize_speed) {
            property_key("brush.stabilizer_mode");
            dropdown(counter++, PropertyBody, {12, y, w, 30}, {tr("brush.displacement"), tr("brush.directional_speed")},
                     cfg.stabilize_adaptive, [this, key](auto n) {
                         if (auto* item = keys.edit_slot(key))
                             item->options.process.stabilize_adaptive = n != 0;
                         rebuild = true;
                     });
            y += 35;
        }
    }
    if ((region && form != Form::Flood && cfg.area == AreaRule::Direct) || (figure && !detailed_pen)) {
        property_group("brush.aa");
        choose("brush.aa", {tr("brush.off"), tr("brush.light"), tr("brush.medium"), tr("brush.strong")},
               &ProcessSettings::antialias_level);
    }
    if ((region || figure) && form != Form::Brush && form != Form::Flood && form != Form::Lasso) {
        property_group("detail.group.snapping");
        toggle("studioTools.snapShape", &ProcessSettings::shape_snap);
    }
    if (route == Output::Symmetry || route == Output::Speed || (route == Output::Focus && curve_input(form)) ||
        form == Form::Polygon)
        number(form == Form::Polygon ? "studioTools.sides" : "studioTools.copies", &ProcessSettings::copies,
               form == Form::Polygon ? 3 : 2, tool == Tool::Effects ? std::max(256u, cfg.copies) : 32);
    if (route == Output::PickPlane) {
        property_group("studioTools.pickPlane");
        property_key("pickPlane.scope");
        dropdown(25540, PropertyBody, {12, y, w, 32},
                 {tr("pickPlane.current"), tr("pickPlane.visible"), tr("studioTools.references"),
                  tr("studioTools.checked"), tr("studioTools.group"), tr("pickPlane.all")},
                 !cfg.all_layers    ? 0
                 : cfg.plane_hidden ? 5
                                    : unsigned(cfg.source) + 1,
                 [this, key](auto n) {
                     if (auto s = keys.edit_slot(key)) {
                         auto& p = s->options.process;
                         p.all_layers = n != 0;
                         p.plane_hidden = n == 5;
                         p.source = (n >= 1 && n <= 4) ? FillSource(n - 1) : FillSource::All;
                         queue_input_settings();
                         rebuild = true;
                     }
                 });
        y += 36;
        property_key("pickPlane.mode");
        dropdown(25541, PropertyBody, {12, y, w, 32}, {tr("pickPlane.cover"), tr("pickPlane.near")}, cfg.plane_nearest,
                 [this, key](auto n) {
                     if (auto s = keys.edit_slot(key)) {
                         s->options.process.plane_nearest = n != 0;
                         queue_input_settings();
                         rebuild = true;
                     }
                 });
        y += 36;
        toggle("pickPlane.light", &ProcessSettings::plane_light);
        if (cfg.all_layers)
            toggle("studioTools.omitSelf", &ProcessSettings::omit_self);
    }
    if (tool == Tool::LayerPick)
        pick_filters(group, cfg, w, y);
    if (route == Output::PickLayer && form != Form::Point) {
        label(25497, PropertyBody, {12, y, w, 42}, tr("pointEntry.pickArea"), 12);
        y += 46;
    }
    if (tool == Tool::Ruler) {
        const auto id = project.active_id();
        auto it = guides.find(id);
        button(
            25484, PropertyBody, {12, y, w, 32}, tr("studioTools.rulerSnap"),
            [this, id] {
                if (auto guide = guides.find(id); guide != guides.end())
                    guide->second.enabled = !guide->second.enabled;
                rebuild = true;
            },
            it != guides.end() && it->second.enabled, it != guides.end());
        y += 37;
        button(
            25485, PropertyBody, {12, y, w, 32}, tr("studioTools.clearRuler"),
            [this, id] {
                guides.erase(id);
                guide_start.reset();
                rebuild = true;
                if (scene().contains(Canvas))
                    scene().invalidate(Canvas);
            },
            false, it != guides.end());
        y += 37;
    }
    property_group("shelf.ink");
    if (tool == Tool::Pen || tool == Tool::Ink || tool == Tool::Brush)
        number("brush.opacity", &ProcessSettings::opacity, 0, 100, true);
    if (detailed_pen)
        brush_properties(w, y);
    else if (painting || tool == Tool::Clone || tool == Tool::Mix) {
        number("brush.opacity", &ProcessSettings::opacity, 0, 100, true);
        if (tool == Tool::FillRegion && route != Output::EraseClosed && route != Output::Clean)
            toggle("studioTools.erase", &ProcessSettings::erase);
        if (painting && tool != Tool::Dot) {
            std::vector<std::string> names;
            for (int id : {0, 2, 8, 14, 16, 15, 1, 7, 11, 5, 21, 22, 3, 9, 4, 18, 17, 19, 20})
                names.push_back(tr("brush.blend." + std::to_string(id)));
            property_key("brush.blend");
            dropdown(
                25486, PropertyBody, {12, y, w, 31}, names, cfg.blend,
                [this, key](auto n) {
                    if (auto s = keys.edit_slot(key))
                        s->options.process.blend = unsigned(n);
                },
                true);
            y += 36;
        }
    }
    property_group("shelf.ink");
    if (painting || figure || tool == Tool::Ink || tool == Tool::Pen || tool == Tool::Brush || tool == Tool::Pencil)
        swatches(w, y);
}
}  // namespace retas::studio
