#include "size_steps.hpp"
#include "app.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio {
using ui::Id;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
bool action_allowed(std::string_view name) {
    static constexpr std::string_view commands[] = {"VIEW_WHOLE",
                                                    "VIEW_DEFAULT",
                                                    "VIEW_REVERSE_HORZ",
                                                    "VIEW_REVERSE_VERT",
                                                    "VIEW_ROTATE_0",
                                                    "VIEW_ROTATE_LEFT_5",
                                                    "VIEW_ROTATE_RIGHT_5",
                                                    "VIEW_ZOOMIN",
                                                    "VIEW_ZOOMOUT",
                                                    "VIEW_SELECTEDGE",
                                                    "STUDIO_ONION",
                                                    "STUDIO_LIGHT_TOGGLE",
                                                    "LIGHTTABLEPALETTE_HIDEALL",
                                                    "LIGHTTABLEPALETTE_SHOWALL",
                                                    "STUDIO_NEXT_FRAME",
                                                    "STUDIO_PREVIOUS_FRAME",
                                                    "CEL_PREVCEL",
                                                    "CEL_NEXTCEL",
                                                    "EDIT_SELECTALL",
                                                    "EDIT_DESELECT",
                                                    "EDIT_SELECTINVERT",
                                                    "EDIT_COPY",
                                                    "STUDIO_REGISTER_LIGHT"};
    return std::ranges::find(commands, name) != std::end(commands) || name.starts_with("OPTION_") ||
           name.starts_with("SDK/");
}
void App::show_popup_panel(Panel type, std::optional<ui::Point> center) {
    if (gesture || helper_drag || dragging || dialog || scene().modal())
        return;
    close_popup_panel();
    const auto v = scene().viewport();
    popup_location = last_pointer.value_or(ui::Point{v.w / 2, v.h / 2});
    popup_rect = {};
    if (center && panels.layout.liquid && (type == Panel::Wheel || type == Panel::Palette)) {
        // Keep the center of the color surface on the ring, including the
        // reserved header. Edge avoidance is applied once by popup_panel().
        popup_location = *center;
        popup_rect = {center->x - 153.f, center->y - 194.5f, 306, 360};
    }
    popup_view = panels.layout.make(type);
    rebuild = true;
}
void App::close_popup_panel() {
    if (!popup_view)
        return;
    panels.layout.panels.erase(popup_view);
    popup_view = 0;
    rebuild = true;
}
void App::popup_panel(Box screen) {
    auto type = panels.layout.panels.at(popup_view).kind;
    auto w = std::min(screen.w - 20,
                      type == Panel::Timing || type == Panel::Filmstrip || type == Panel::ToolDetail ? 600.f : 306.f);
    auto h =
        std::min(screen.h - 20, type == Panel::ToolDetail || type == Panel::Assignments || type == Panel::Versions ||
                                        type == Panel::LightTable || type == Panel::Batch
                                    ? 548.f
                                : type == Panel::Timing    ? 248.f
                                : type == Panel::Filmstrip ? 150.f
                                : type == Panel::Channels  ? 186.f
                                                           : 360.f);
    Box box{std::clamp(popup_location.x - 25, 10.f, screen.w - w - 10),
            std::clamp(popup_location.y - 38, 10.f, screen.h - h - 10), w, h};
    if (!popup_rect.empty()) {
        w = std::min(screen.w - 20, popup_rect.w);
        h = std::min(screen.h - 20, popup_rect.h);
        box = {std::clamp(popup_rect.x, 10.f, screen.w - w - 10), std::clamp(popup_rect.y, 10.f, screen.h - h - 10), w,
               h};
    }
    Widget modal{Dlg, 0, Kind::Modal, box, 35};
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    modal.radius = 16;
    modal.on_event = [this, box](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Dismiss || (e.type == ui::Input::Down && !box.contains(e.position)))
            close_popup_panel();
    };
    put(modal);
    const bool rotate = type == Panel::Timing || type == Panel::Filmstrip;
    const bool colors = panels.layout.liquid && (type == Panel::Wheel || type == Panel::Palette);
    label(965, Dlg, {15, 6, w - ((rotate || colors) ? 92.f : 64.f), 26}, panel_type(type).title(), 14);
    if (colors) {
        const auto target = type == Panel::Wheel ? Panel::Palette : Panel::Wheel;
        icon(15729, Dlg, {w - 71, 5, 28, 27}, symbol(target), panel_type(target).title(), [this, box, target] {
            popup_rect = box;
            panels.layout.panels.at(popup_view).kind = target;
            rebuild = true;
        });
    }
    icon(966, Dlg, {w - 39, 5, 28, 27}, Glyph::Close, tr("actions.close_pop_up"), [this] { close_popup_panel(); });
    panels.building = popup_view;
    if (rotate)
        icon(PanelOrientation, Dlg, {w - 71, 5, 28, 27}, Glyph::Orientation,
             tr(panels.layout.panels.at(popup_view).vertical ? "panel_menu.horizontal" : "panel_menu.vertical"),
             [this, view = popup_view] { rotate_floating_panel(view); });
    auto id = type == Panel::Tools                                  ? ToolsBody
              : property_panel(type)                                ? PropertyBody
              : (type == Panel::Exposure || type == Panel::Drawing) ? InspectorBody
                                                                    : PanelScroll;
    put({id, Dlg, Kind::Group, {5, 37, w - 10, h - 45}});
    panel_contents(type, {0, 0, w - 10, h - 45});
    if (panels.layout.liquid)
        panel_sizer(popup_view, Dlg, box, screen.inset(10), popup_location.x > screen.w / 2,
                    popup_location.y > screen.h / 2);
    panels.building = 0;
}
double App::next_width(ToolSize size, bool larger) {
    if (preferences_.exponential_size)
        return size_steps.next(keys.current(options.tool), size.value(), preferences_.brush_size_base, size.step(),
                               size.maximum(), larger);
    return size.metric ? size.value() + (larger ? 1 : -1) * size.step()
                       : next_pixel_size(size.value(), larger, size.maximum(), true);
}
double App::next_tip_size(const brush::Style& style, bool larger) {
    if (preferences_.exponential_size)
        return size_steps.next(keys.current(options.tool), style.size, preferences_.brush_size_base,
                               style.unit ? .01 : .1, std::max(2000., style.size), larger);
    return next_material_size(style.size, style.unit, larger);
}
void App::option_command(std::string_view name) {
    if ((name == "OPTION_SMALLER" || name == "OPTION_LARGER") && keys.size_locked(options.tool)) {
        message(tr("pen.sizeLocked"));
        return;
    }
    auto& o = options;
    auto t = o.tool;
    if (auto* slot = keys.routed(t, t); slot && name != "OPTION_COLOR_PREVIOUS" && name != "OPTION_ERASE_POINT" &&
                                        name != "OPTION_ERASE_WHOLE" && name != "OPTION_ERASE_TRIM") {
        auto output = slot->target();
        auto& cfg = slot->options.process;
        if (name == "OPTION_SMALLER" || name == "OPTION_LARGER") {
            const bool larger = name == "OPTION_LARGER";
            if (output == Tool::Ink && slot->options.ink_style) {
                auto& style = *slot->options.ink_style;
                slot->scale_material(next_tip_size(style, larger));
            } else if (auto size = tool_size(t, o, keys))
                size.set(next_width(size, larger));
            else {
                message(tr("actions.unavailable_for") + tool_name(output));
                return;
            }
            preview_brush_size();
        } else if (name == "OPTION_PRESSURE" &&
                   (output == Tool::Pen || output == Tool::Brush || output == Tool::Eraser || output == Tool::Mix ||
                    output == Tool::Liquify))
            cfg.pressure = !cfg.pressure;
        else if ((name == "OPTION_OPACITY_UP" || name == "OPTION_OPACITY_DOWN") &&
                 (output == Tool::Ink || output == Tool::Pen || output == Tool::Brush || output == Tool::Dot ||
                  output == Tool::Mix || output == Tool::FillRegion || output == Tool::Gradient ||
                  output == Tool::Clone))
            cfg.opacity = unsigned(std::clamp(int(cfg.opacity) + (name == "OPTION_OPACITY_UP" ? 5 : -5), 0, 100));
        else {
            message(tr("actions.unavailable_for") + tool_name(output));
            return;
        }
        queue_input_settings();
        cursor_dirty = rebuild = true;
        return;
    }
    if (((keys.target(t) == Tool::Eraser && active_tip() && active_tip()->eraser_tip() &&
          (name == "OPTION_SMALLER" || name == "OPTION_LARGER")) ||
         keys.target(t) == Tool::Ink) &&
        (name == "OPTION_SMALLER" || name == "OPTION_LARGER" || name == "OPTION_PRESSURE" ||
         name == "OPTION_SYNC_SIZE" || name == "OPTION_OPACITY_DOWN" || name == "OPTION_OPACITY_UP" ||
         name == "OPTION_STABILIZE")) {
        ink_action(name);
        return;
    }
    auto unavailable = [&] { message(tr("actions.unavailable_for") + tool_name(t)); };
    if (name == "OPTION_SMALLER" || name == "OPTION_LARGER") {
        auto width = tool_size(t, o, keys);
        if (!width) {
            unavailable();
            return;
        }
        const bool larger = name == "OPTION_LARGER";
        width.set(next_width(width, larger));
        preview_brush_size();
        message(tool_name(t) + " · " + width.text());
    } else if (name == "OPTION_PRESSURE") {
        auto* pressure = t == Tool::Pen      ? &o.pen.pressure
                         : t == Tool::Brush  ? &o.brush.pressure_on
                         : t == Tool::Eraser ? &o.eraser.pressure_on
                                             : nullptr;
        if (!pressure) {
            unavailable();
            return;
        }
        *pressure = !*pressure;
        message(*pressure ? tr("actions.pressure_enabled") : tr("actions.pressure_disabled"));
    } else if (name == "OPTION_SYNC_SIZE" && t == Tool::Eraser)
        o.eraser.sync_view_scale = !o.eraser.sync_view_scale;
    else if (name == "OPTION_OPACITY_DOWN" || name == "OPTION_OPACITY_UP") {
        if (t != Tool::Pen && t != Tool::Brush && t != Tool::Pencil) {
            unavailable();
            return;
        }
        ink_opacity = std::clamp(ink_opacity + (name == "OPTION_OPACITY_DOWN" ? -.05f : .05f), 0.f, 1.f);
        message(tr("actions.opacity") + std::to_string(int(std::round(ink_opacity * 100))) + "%");
    } else if (name == "OPTION_STABILIZE" && t == Tool::Pen)
        o.pen.sampling = !o.pen.sampling;
    else if (name == "OPTION_MAGNET" && t == Tool::Pen)
        o.pen.magnet = !o.pen.magnet;
    else if (name == "OPTION_TAPER_IN" && t == Tool::Pen)
        o.pen.in_on = !o.pen.in_on;
    else if (name == "OPTION_TAPER_OUT" && t == Tool::Pen)
        o.pen.out_on = !o.pen.out_on;
    else if (name == "OPTION_ERASER_CIRCLE" && t == Tool::Eraser)
        o.eraser.pattern_raw = o.eraser.pattern_raw ? 0 : 1;
    else if (name == "OPTION_ERASE_POINT" || name == "OPTION_ERASE_WHOLE" || name == "OPTION_ERASE_TRIM") {
        if (!tool_choice(Tool::Eraser)) {
            unavailable();
            return;
        }
        select_tool(Tool::Eraser);
        const auto method = name == "OPTION_ERASE_POINT" ? 0 : name == "OPTION_ERASE_WHOLE" ? 1 : 2;
        if (auto* slot = keys.edit_slot(keys.current(Tool::Eraser));
            slot && slot->eraser_tip() && slot->route.empty()) {
            update_brush([&](auto& style) {
                style.vector_erase = true;
                style.erase_mode = method == 2 ? 1 : method == 1 ? 2 : 0;
            });
        } else if (slot && !slot->route.empty() && slot->target() == Tool::Eraser)
            slot->options.process.erase_method = unsigned(method);
        else
            o.eraser.vector_eraser_type = method;
    } else if (name == "OPTION_COLOR_PREVIOUS" && recent_colors.size() > 1)
        set_color(recent_colors[1]);
    else {
        unavailable();
        return;
    }
    queue_input_settings();
    rebuild = true;
}
void App::execute_action(std::string_view id) {
    auto it = std::ranges::find(keys.actions, id, &AutoAction::id);
    if (it == keys.actions.end() || it->steps.empty() || gesture || helper_drag || dialog)
        return;
    const auto sequence = *it;
    for (const auto& step : sequence.steps) {
        if (step.starts_with("TOOL/")) {
            if (!native_tool(std::string_view(step).substr(5)))
                throw std::invalid_argument(tr("actions.this_action_uses_an_unavailable_tool"));
        } else if (step.starts_with("BRUSH/")) {
            if (!keys.slot(std::string_view(step).substr(6)))
                throw std::invalid_argument(tr("actions.this_action_uses_an_unavailable_sub_tool"));
        } else if (!action_allowed(step))
            throw std::invalid_argument(tr("actions.this_command_cannot_be_added_to_an_action"));
    }
    if (shortcuts_open) {
#ifndef RETAS_MOBILE
        if (std::ranges::any_of(sequence.steps, [](auto& step) { return step.starts_with("SDK/"); })) {
            auto run = [this, name = std::string(id), serial = project_serial, view = project.view_epoch()] {
                if (serial != project_serial || view != project.view_epoch() || scene().modal() || home.visible) {
                    message(tr("work.stale"));
                    return;
                }
                execute_action(name);
            };
            exit_bindings([this, run = std::move(run)] {
                sdk_action_after_layout = run;
                rebuild = true;
            });
            return;
        }
#endif
        exit_bindings([this, name = std::string(id)] { execute_action(name); });
        return;
    }
    for (const auto& step : sequence.steps) {
        if (step.starts_with("TOOL/"))
            select_tool(*native_tool(std::string_view(step).substr(5)));
        else if (step.starts_with("BRUSH/")) {
            auto* s = keys.slot(std::string_view(step).substr(6));
            choose_tool(s->tool, s->id);
        } else if (!dispatch_shortcut(step))
            return;
        if (modal_mapping || dialog || opening.valid())
            return;
#ifndef RETAS_MOBILE
        if (sdk_form)
            return;
#endif
    }
    message(tr("actions.ran") + display_title(sequence.title));
}
}  // namespace retas::studio
