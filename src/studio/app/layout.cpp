#include "app.hpp"
#include "tool_palette.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace retas::studio {
using ui::Align;
using ui::Color;
using ui::Id;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
std::string tool_name(Tool t) {
    switch (t) {
    case Tool::Wand:
        return tr("key_manager.magic_wand");
    case Tool::Trace:
        return tr("selection.brush");
    case Tool::Object:
        return tr("key_manager.select_object");
    case Tool::Dust:
        return tr("key_manager.remove_dust");
    case Tool::Transform:
        return tr("key_manager.transform_selection");
    case Tool::Mix:
        return tr("studioTools.mix");
    case Tool::Liquify:
        return tr("studioTools.liquify");
    case Tool::FillRegion:
        return tr("studioTools.fillRegion");
    case Tool::Gradient:
        return tr("studioTools.gradient");
    case Tool::SelectRegion:
        return tr("studioTools.selectRegion");
    case Tool::Ruler:
        return tr("studioTools.ruler");
    case Tool::Clone:
        return tr("studioTools.clone");
    case Tool::Dot:
        return tr("studioTools.dot");
    case Tool::Figure:
        return tr("studioTools.figures");
    case Tool::Comic:
        return tr("studioTools.comic");
    case Tool::Effects:
        return tr("studioTools.effects");
    case Tool::Redraw:
        return tr("studioTools.redraw");
    case Tool::LayerPick:
        return tr("studioTools.pickLayer");
    case Tool::Text:
        return tr("key_manager.text");
    case Tool::Ink:
        return tr("brush.tool");
    case Tool::Pen:
        return tr("layout.pen");
    case Tool::Eraser:
        return tr("layout.eraser");
    case Tool::Brush:
        return tr("layout.brush");
    case Tool::Pencil:
        return tr("layout.pencil");
    case Tool::Bucket:
        return tr("layout.fill");
    case Tool::Hand:
        return tr("layout.hand");
    case Tool::Push:
        return tr("layout.push_line");
    case Tool::Width:
        return tr("layout.line_width");
    case Tool::Inspect:
        return tr("inspection.control_points");
    case Tool::Zoom:
        return tr("layout.zoom");
    case Tool::Rotate:
        return tr("layout.rotate");
    case Tool::Dropper:
        return tr("layout.eyedropper");
    case Tool::Line:
        return tr("inspection.straight_line");
    case Tool::Curve:
        return tr("layout.curve");
    case Tool::Smooth:
        return tr("layout.smooth_line");
    case Tool::Join:
        return tr("layout.connect_lines");
    case Tool::Rectangle:
        return tr("layout.marquee");
    case Tool::LightMove:
        return tr("layout.move_light_table");
    case Tool::Move:
        return tr("drawing_tools.move_layer");
    case Tool::SelectLine:
        return tr("layout.select_line");
    case Tool::Shape:
        return tr("layout.shape");
    case Tool::Polyline:
        return tr("layout.polyline");
    }
    return {};
}
std::string exposure_marker(const ScoreCell& cell, NativePreferenceEncoding enc) {
    try {
        auto value = exposure(cell, enc);
        switch (value.mark) {
        case Mark::Drawing:
            return value.label;
        case Mark::Blank:
            return "×";
        case Mark::Hold:
            return "│";
        case Mark::Inbetween:
            return "○";
        case Mark::Reverse:
            return "●";
        }
    } catch (const std::exception&) {
    }
    return "?";
}
void App::put(Widget widget) {
    if (building_properties && collect_property(widget))
        return;
    if (widget.kind == Kind::Button || widget.kind == Kind::TextField || widget.kind == Kind::Dropdown) {
        bool apply = preferences_.placement == GlassPlacement::Panels;
        if (preferences_.placement == GlassPlacement::Overlays)
            for (auto id = widget.parent; id && scene().contains(id); id = scene().get(id).parent)
                if (scene().get(id).kind == Kind::Modal) {
                    apply = true;
                    break;
                }
        widget.control_glass = apply;
    }
    if (building_status) {
        widget.adaptive_ink = true;
        if (widget.kind == Kind::Button)
            widget.plain = true;
    }
    if ((wallpaper.image && appearance.opacity) || (!home.visible && !panels.layout.liquid))
        widget.glass_on_background = false;
    const auto view = panels.building;
    const auto local = widget.id;
    if (view) {
        auto& map = panels.controls[view];
        if (widget.parent && map.contains(widget.parent))
            widget.parent = map.at(widget.parent);
        if (scene().contains(local))
            widget.id = dynamic_id++;
        map[local] = widget.id;
    }
    const auto floating = panels.floating;
    if (document_parent && !widget.parent) {
        widget.parent = document_parent;
        widget.bounds.x -= document_origin.x;
        widget.bounds.y -= document_origin.y;
    }
    if (floating && !widget.parent) {
        if (auto it = panels.detached.find(floating); it != panels.detached.end()) {
            widget.surface = floating;
            widget.bounds.x -= it->second.x;
            widget.bounds.y -= it->second.y;
        }
    }
    if (widget.on_event || floating) {
        widget.on_event = [this, view, floating, local, fn = std::move(widget.on_event)](ui::Scene& s, Id id,
                                                                                         const ui::Event& e) {
            try {
                auto& dock = panels.layout.dock;
                if (floating && e.type == ui::Input::Down && !dock.state().floats.empty() &&
                    dock.state().floats.back().root != floating) {
                    dock.raise(floating);
                    panels.changed = rebuild = true;
                }
                if (e.type == ui::Input::Move || e.type == ui::Input::Down)
                    last_pointer = e.position;
                if (view && local != ColorMode && !(local >= 27241 && local <= 27247) && local != 26803 &&
                    local != 20740 && local != 20741 && local != 842 && local != SubviewSheetBox + 2 &&
                    local != BrowserFolders && local != BrowserScale && local != BrowserName &&
                    e.type == ui::Input::Change && s.contains(id) &&
                    panels.layout.panels.at(view).kind != Panel::Assignments &&
                    panels.layout.panels.at(view).kind != Panel::Subtools &&
                    panels.layout.panels.at(view).kind != Panel::Versions) {
                    const auto& c = s.get(id);
                    if (c.kind == Kind::TextField)
                        sync_text(local, c.text);
                    else if (c.kind == Kind::Slider || c.kind == Kind::Dropdown)
                        sync_value(local, c.value);
                }
                const auto property_edit = view && panels.layout.panels.contains(view) &&
                                           property_panel(panels.layout.panels.at(view).kind) && s.contains(id) &&
                                           ((e.type == ui::Input::Change && s.get(id).kind != Kind::TextField) ||
                                            (e.type == ui::Input::Action && s.get(id).kind == Kind::Button) ||
                                            (e.type == ui::Input::Up && s.get(id).kind == Kind::Canvas));
                if (fn)
                    fn(s, id, e);
                if (property_edit)
                    queue_input_settings();
            } catch (const std::exception& ex) {
                cancel();
                message(tr(ex.what()));
            }
        };
    }
    if (in_panel_context) {
        linked_widgets.insert(widget.id);
        if (widget.paint)
            widget.paint = [this, draw = std::move(widget.paint)](ui::Painter& p, Box box) {
                with_panel_document([&] { draw(p, box); });
            };
    }
    scene().put(std::move(widget));
}
void App::sync_text(Id local, const std::string& text) {
    for (auto id : panels.all(local))
        if (scene().contains(id))
            scene().set_text(id, text);
}
void App::sync_value(Id local, double value) {
    for (auto id : panels.all(local))
        if (scene().contains(id))
            scene().set_value(id, value);
}
void App::redraw(Id local) {
    for (auto id : panels.all(local))
        scene().invalidate(id);
}
void App::icon(Id id, Id parent, Box r, Glyph image, std::string tip, std::function<void()> action, bool selected,
               bool enabled, float size) {
    Widget w{id, parent, Kind::Button, r};
    w.plain = true;
    w.enabled = enabled;
    w.selected = selected;
    w.tip = std::move(tip);
    w.radius = std::min(r.w, r.h) * .5f;
    w.paint = [this, enabled, selected, image, size, adaptive = building_status](auto& p, auto r) {
        auto c = ui::palette(scene().theme());
        auto ink = selected ? c.on_accent : adaptive ? p.contrast_ink(r, c.ink) : c.ink;
        if (!enabled)
            ink.a = .34f;
        glyph(p, r, image, ink, size);
    };
    w.on_event = [action = std::move(action)](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Action)
            action();
    };
    put(std::move(w));
}
void App::label(Id id, Id parent, Box b, std::string text, float size, Align align) {
    Widget w{id, parent, Kind::Label, b, 0, std::move(text)};
    w.font_size = size;
    w.align = align;
    put(std::move(w));
}
void App::button(Id id, Id parent, Box b, std::string text, std::function<void()> fn, bool selected, bool enabled,
                 std::string tip) {
    Widget w{id, parent, Kind::Button, b, 0, std::move(text)};
    w.tip = std::move(tip);
    w.selected = selected;
    w.enabled = enabled;
    w.radius = 7;
    w.on_event = [fn = std::move(fn)](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Action)
            fn();
    };
    put(std::move(w));
}
void App::slider(Id id, Id parent, Box b, double lo, double hi, double v, std::function<void(double)> fn) {
    Widget w{id, parent, Kind::Slider, b};
    w.minimum = lo;
    w.maximum = hi;
    w.value = v;
    w.on_event = [fn = std::move(fn)](auto& s, Id id, const auto& e) {
        if (e.type == ui::Input::Change)
            fn(s.get(id).value);
    };
    put(std::move(w));
}
void App::dropdown(Id id, Id parent, Box b, std::vector<std::string> items, std::size_t v,
                   std::function<void(std::size_t)> fn, bool flip_choices) {
    Widget w{id, parent, Kind::Dropdown, b};
    w.flip_choices = flip_choices;
    w.items = std::move(items);
    w.value = double(v);
    w.enabled = !w.items.empty();
    w.on_event = [fn = std::move(fn)](auto& s, Id id, const auto& e) {
        if (e.type == ui::Input::Change)
            fn(std::size_t(s.get(id).value));
    };
    put(std::move(w));
}
void App::plugin_controls(unsigned slot, Id parent, float& y, float width) {
    for (const auto& c : plugins.controls()) {
        if (c.slot != slot)
            continue;
        place_control(c, dynamic_id, parent, y, width);
    }
}
void App::place_control(const Control& c, Id& id, Id parent, float& y, float width) {
    const auto invoke = [this, key = c.plugin, number = c.id](double value) {
        const auto code = plugins.activate(key, number, value);
        if (code != RETAS_OK) {
            message(tr("layout.extension_did_not_run") + std::to_string(code));
            rebuild = true;
        }
    };
    if (c.kind == RETAS_SLIDER) {
        label(id++, parent, {12, y, width - 24, 20}, c.label, 12);
        y += 21;
        slider(id++, parent, {12, y, width - 24, 26}, c.minimum, c.maximum, c.value, invoke);
        y += 32;
    } else if (c.kind == RETAS_DROPDOWN) {
        dropdown(id++, parent, {12, y, width - 24, 30}, c.items, std::size_t(c.value), invoke);
        y += 36;
    } else {
        button(id++, parent, {12, y, width - 24, 30}, c.label, [invoke] { invoke(0); }, false, true, c.tip);
        y += 36;
    }
}
void App::pick_file(bool directory) {
    if (dialog || opening.valid())
        return;
    if (!directory) {
        choose_image(PickContent::Document,
                     [this](auto file, auto lease, bool) { open(std::move(file), std::move(lease)); });
        return;
    }
    dialog = true;
    window->open_folder([this](std::string path) {
        dialog = false;
        if (!path.empty())
            open(path_of(path));
    });
}
void App::header(Box b) {
    const auto w = b.w, h = b.h;
    float x = 3;
    // Leave room for compact mode and the workspace picker even if a
    // narrow command panel can only fit the two outer capsules.
    const float step = std::clamp(std::floor((w - x - 32) / 14), std::min(30.f, (w - x - 20) / 4), 34.f);
    const int slots = int((w - x - 32) / step);
    auto group = [&](int count) {
        const auto id = dynamic_id++;
        Widget g{id, PanelScroll, Kind::Panel, {x, (h - 36) / 2, step * count + 6, 36}};
        g.translucent = preferences_.placement == GlassPlacement::Panels;
        g.glass_on_background = !panels.floating && !panels.layout.liquid && !popup_view;
        g.radius = 18;
        put(g);
        x += step * count + 12;
        return id;
    };
    auto pos = [step](int i) { return Box{3 + i * step, 3, step, 30}; };
    const bool edit = !file_view.open && project.editable();
    auto* d = edit ? project.active().document.get() : nullptr;
    auto* grid = xview.open && !motion ? project.sheet() : nullptr;
    const bool shadow_button = slots >= 8;
    const bool large = slots >= 14;
    const bool show_new = slots >= 12;
    const bool normal = slots >= 11;
    const bool small = slots >= 7;
    const bool can_close = slots >= 5;
    const bool project_save = file_view.open || grid || (project.sheet() && project.folder_project() && !edit);
    auto commands = group(2 + int(normal) + int(show_new) + int(large) + int(can_close));
    int j = 0;
    if (show_new)
        icon(
            107, commands, pos(j++), Glyph::New, tr("key_manager.new_drawing"), [this] { new_dialog(); }, false,
            !opening.valid());
    icon(
        102, commands, pos(j++), Glyph::Folder, tr("layout.open_project_folder"), [this] { pick_file(true); }, false,
        !opening.valid());
    if (normal)
        icon(
            103, commands, pos(j++), Glyph::File, tr("key_manager.open_file"), [this] { pick_file(false); }, false,
            !opening.valid());
    icon(
        104, commands, pos(j++), Glyph::Save,
        tr(project_save || project.packed() || project.clip_file() || project.spider_file() ||
                   project.timeline_count() > 1 || project.first_sheet_pending()
               ? "cut.save"
               : "layout.save_current_drawing"),
        [this, project_save] {
            if (project_save)
                save_all();
            else
                save();
        },
        false, project_save || edit);
    if (large)
        icon(116, commands, pos(j++), Glyph::SaveAs, tr("layout.save_drawing_as"), [this] { save(true); }, false, edit);
    if (can_close)
        icon(
            20305, commands, pos(j), Glyph::CloseProject, tr("cut.close_current"), [this] { cut_page(CutPage::Close); },
            false, project_serial && !opening.valid() && !busy());
    if (small) {
        auto history = group(2 + int(shadow_button));
        icon(
            105, history, pos(0), Glyph::Undo, tr(grid ? "inspector.undo_sheet" : "layout.undo_on_this_drawing"),
            [this] { menu_action("EDIT_UNDO"); }, false, !motion && (grid ? grid->can_undo() : can_replay(false)));
        icon(
            106, history, pos(1), Glyph::Redo, tr(grid ? "inspector.redo_sheet" : "layout.redo_on_this_drawing"),
            [this] { menu_action("EDIT_REDO"); }, false, !motion && (grid ? grid->can_redo() : can_replay(true)));
        if (shadow_button)
            icon(
                15727, history, pos(2), Glyph::ShadowLayer, tr("shadow.new"), [this] { layer_command("STUDIO_NEW_SHADOW"); },
                false,
                d && d->data.dga && !d->data.unrestored_external_content && !motion && !grid &&
                    std::ranges::find(d->data.layers, 0x10040000u, &Layer::family) == d->data.layers.end());
    }
    auto right = int(std::clamp(std::floor((w - x - 8) / step), 2.f, 5.f));
    x = std::max(x, w - right * step - 8);
    auto views = group(right);
    int n = 0;
    if (right >= 5)
        icon(108, views, pos(n++), Glyph::Plugin, tr("dialogs.extensions"), [this] { modal_plugins = rebuild = true; });
    if (right >= 4)
        icon(117, views, pos(n++), Glyph::Keyboard, tr("layout.shortcuts_modifiers"), [this] { open_shortcuts(); });
    if (right >= 3)
        icon(109, views, pos(n++), Glyph::Settings, tr("key_manager.settings"),
             [this] { modal_settings = rebuild = true; });
    icon(LiquidEnter, views, pos(n++), Glyph::Focus, tr("liquid.enter"), [this] { set_compact(true); });
    icon(118, views, pos(n), Glyph::Layout, tr("layout.workspace_add_panels"), [this] { open_workspace(); });
}
void App::tools(Box b) {
    constexpr int count = 23;
    const float step =
        panels.layout.panels.at(panels.building).compact ? 28.f : std::clamp((b.h - 51) / float(count) - 1, 29.f, 36.f);
    const int cols = std::max(1, int((b.w - 6) / step));
    const float x = (b.w - step * cols) * .5f;
    float y = 4;
    int column = 0;
    auto next = [&]() {
        Box r{x + column * step, y, step, step};
        if (++column >= cols) {
            column = 0;
            y += step + 1;
        }
        return r;
    };
    auto divider = [&]() {
        if (column) {
            column = 0;
            y += step + 1;
        }
        Widget rule{dynamic_id++, ToolsBody, Kind::Group, {8, y + 5, b.w - 16, 1}};
        rule.paint = [this](auto& p, auto b) { p.box(b, ui::palette(scene().theme()).edge); };
        put(std::move(rule));
        y += 11;
    };
    const auto* selected = keys.slot(keys.current(options.tool));
    auto selected_box = selected ? selected->shelf() : options.tool;
    if (selected_box == Tool::Ink || selected_box == Tool::Pencil || selected_box == Tool::Brush)
        selected_box = Tool::Pen;
    const auto selected_class = class_key(tool_family(options.tool).tag);
    const auto view = panels.building;
    auto entry = [&](Id local, Tool owner, const OrbGroup& family, std::string hint, bool active, bool custom) {
        const auto root = class_key(family.tag);
        const auto token = custom ? root : tool_code(owner);
        const auto key = std::ranges::find_if(
            keys.tools, [&](const auto& b) { return b.subtool.empty() && b.name == token && b.key; });
        if (key != keys.tools.end())
            hint += "    " + keys.describe(key->key, key->modifiers);
        const auto style = mark_for(keys, token);
        Widget button{local, ToolsBody, Kind::Button, next()};
        button.tip = button.accessible_name = std::move(hint);
        button.plain = button.context_menu = true;
        button.radius = step * .5f;
        button.selected = active;
        button.paint = [this, style, owner, active, local, view](ui::Painter& p, Box box) {
            const auto c = ui::palette(scene().theme());
            tool_mark(p, box, style, symbol(owner), active ? c.on_accent : c.ink, box.w * .59f);
            if (auto id = panels.control(view, local); id && shelf_hover.target == *id)
                p.box(box.inset(1), ui::Color::rgb(0, 0), 6, c.accent, 2);
        };
        button.on_event = [this, owner, token, custom](ui::Scene&, Id id, const ui::Event& e) {
            if (e.type == ui::Input::Context)
                tool_symbol_menu(id, e.position, token, owner);
            if (e.type == ui::Input::Action) {
                if (custom || !keys.box_parent.empty())
                    select_palette(token);
                else
                    select_shelf(owner);
            }
        };
        put(std::move(button));
        class_targets[*panels.control(view, local)] = family.tag;
    };
    auto tool = [&](Tool t) {
        const auto& family = orb_group(t);
        if (t != family.tools.front() && keys.parent_of(t) != family.tag)
            return;
        const bool chosen =
            class_key(family.tag) == selected_class &&
            (selected_box == t || (t == family.tools.front() && orb_group(selected_box).tag != family.tag));
        entry(ToolStart + unsigned(t), t, family, t == Tool::Pen ? tr("brush.unified") : tool_name(t), chosen, false);
    };
    tool(Tool::Pen);
    for (auto& [id, name] : keys.custom_classes) {
        const auto& group = palette_group(id, Tool::Pen);
        entry(dynamic_id++, group.tools.front(), group, name, selected_class == id, true);
    }
    // Keep the palette stable across changes of layer or cel.
    tool(Tool::Eraser);
    tool(Tool::Bucket);
    tool(Tool::LightMove);
    tool(Tool::SelectRegion);
    tool(Tool::Dropper);
    tool(Tool::Line);
    tool(Tool::Curve);
    divider();
    tool(Tool::Join);
    tool(Tool::Smooth);
    tool(Tool::Width);
    tool(Tool::Push);
    tool(Tool::Inspect);
    divider();
    tool(Tool::Rectangle);
    tool(Tool::Wand);
    tool(Tool::Trace);
    tool(Tool::Transform);
    tool(Tool::Object);
    tool(Tool::Text);
    tool(Tool::Dust);
    tool(Tool::Move);
    tool(Tool::Hand);
    tool(Tool::Zoom);
    tool(Tool::Rotate);
    divider();
    tool(Tool::Mix);
    tool(Tool::Liquify);
    tool(Tool::Clone);
    tool(Tool::Dot);
    tool(Tool::FillRegion);
    tool(Tool::Gradient);
    tool(Tool::LayerPick);
    tool(Tool::Ruler);
    tool(Tool::Figure);
    tool(Tool::Comic);
    tool(Tool::Effects);
    tool(Tool::Redraw);
    auto receiver = dynamic_id++;
    Widget add{receiver, ToolsBody, Kind::Canvas, next()};
    add.tip = add.accessible_name = tr("shelf.detachHint");
    add.paint = [this, receiver, view](ui::Painter& p, Box r) {
        const auto theme = ui::palette(scene().theme());
        auto selected = moving_box && panels.control(view, receiver) == shelf_hover.target;
        const auto c = selected ? theme.accent : theme.secondary;
        p.box(r.inset(3), ui::Color::rgb(0, 0), 6, c, selected ? 2 : 1);
        glyph(p, r, Glyph::Add, c, r.w * .47f);
    };
    add.on_event = [this](auto&, auto, const auto& event) {
        if (event.type == ui::Input::Down)
            message(tr("shelf.detachHint"));
    };
    put(std::move(add));
    class_targets[*panels.control(view, receiver)] = {};
    divider();
    icon(113, ToolsBody, next(), Glyph::Fit, tr("key_manager.fit_to_window"), [this] { reset_view(); });
    icon(
        114, ToolsBody, next(), Glyph::Onion, tr("layout.onion_skin_adjacent_exposures"),
        [this] {
            onion = !onion;
            rebuild = true;
        },
        onion);
    auto newer =
        std::ranges::any_of(project.references(), [this](auto ref) { return bool(project.drawing(ref.id).available); });
    icon(
        181, ToolsBody, next(), Glyph::Light,
        newer ? tr("layout.light_table_update_available") : tr("layout.light_table_and_pinned_references"),
        [this] {
            modal_references = rebuild = true;
            reference_start = 0;
        },
        newer);
    icon(115, ToolsBody, next(), Glyph::Orientation, tr("layout.switch_timeline_orientation"),
         [this] { change_timeline(!vertical); });
    if (column)
        y += step;
    y += 8;
    if (b.w >= 132)
        plugin_controls(RETAS_TOOL_PANEL, ToolsBody, y, b.w);
    else if (std::ranges::any_of(plugins.controls(), [](auto& c) { return c.slot == RETAS_TOOL_PANEL; })) {
        icon(119, ToolsBody, {x, y, step, step}, Glyph::Plugin, tr("layout.extension_controls"), [this] {
            control_start = 0;
            modal_controls = rebuild = true;
        });
        y += step;
    }
    scroll_panel(ToolsBody, y + 5, step);
}
void App::document_panel(Box b) {
    if (b.empty())
        return;
    if (file_view.open && !motion) {
        file_workspace(b);
        return;
    }
    if (xview.open && project.has_sheet_view() && !motion) {
        sheet_workspace(b);
        return;
    }
    const bool progress = project.production() && project.sheet() && !motion;
    const bool has_tabs = !panels.layout.liquid && !hide_panels && panels.layout.tabs && b.h > 98 && b.w >= 150;
    const bool files_button = file_mode_available() && b.w >= 312;
    const bool inline_progress = progress && has_tabs && b.w >= (files_button ? 438 : 374);
    if (has_tabs) {
        const auto end = b.w - (inline_progress ? 91.f : 0.f);
        constexpr float line = 30;
        Widget tabrow{DocTabs, 0, Kind::Group, {b.x, b.y, b.w, line}};
        tabrow.paint = [this](auto& p, Box v) { p.control(v, ui::palette(scene().theme()).panel, 12); };
        put(tabrow);
        float x = 4;
        if ((project.has_sheet_view() && b.w >= 231) || files_button) {
            const float cell = b.w >= (files_button ? 400 : 320) ? 57 : 38;
            std::vector<SwitchChoice> modes{{20821, tr("reference.drawing"), [] {}}};
            if (project.has_sheet_view())
                modes.push_back({SheetToggle, tr("xsheet.title"), [this] { toggle_sheet(); }});
            if (files_button)
                modes.push_back({FileMode, tr("files.tab"), [this] { show_files(); }, {}, true, tr("files.title")});
            const auto width = (cell + 2) * modes.size();
            switch_row(20821, DocTabs, {3, 0, width, 30}, std::move(modes), 0, active_view);
            x = width + 5;
        }
        std::vector<const Drawing*> open;
        if (!project.blank())
            closed_tabs.erase(project.active_id());
        for (const auto& d : project.drawings())
            if (!closed_tabs.contains(d.id))
                open.push_back(&d);
        auto count = open.size();
        if (count) {
            const auto available = std::max(1, int((end - x - 74) / 102));
            auto active =
                project.active_id() ? std::size_t(std::ranges::find(open, &project.active()) - open.begin()) : 0;
            auto start = active > std::size_t(available / 2) ? active - available / 2 : 0;
            start = std::min(start, count > std::size_t(available) ? count - available : 0);
            const float step = std::min(152.f, (end - x - 72) / float(available));
            for (std::size_t n = start; n < std::min(count, start + available); ++n) {
                auto& d = *open[n];
                auto id = d.id;
                bool current = id == project.active_id() && !project.blank();
                Widget tab{dynamic_id++,
                           DocTabs,
                           Kind::Button,
                           {x, 2, step - (current ? 25 : 2), 26},
                           0,
                           d.name + (d.document->modified() ? " •" : "")};
                tab.tip = d.name;
                tab.plain = true;
                tab.selected = current;
                tab.font_size = 12;
                tab.on_event = [this, id](auto&, auto, const auto& e) {
                    if (e.type == ui::Input::Action)
                        activate(id);
                };
                put(std::move(tab));
                if (current)
                    icon(
                        3671, DocTabs, {x + step - 25, 2, 23, 26}, Glyph::Close, tr("tabs.close"),
                        [this] { close_drawing(); }, false, true, 13);
                x += step;
            }
        }
        if (inline_progress)
            canvas_completion(DocTabs, {end - 68, 1, 87, 28});
        icon(
            222, DocTabs, {b.w - 67, 1, 31, 28}, Glyph::Ruler, tr("layout.toggle_rulers"),
            [this] {
                panels.layout.rulers = !panels.layout.rulers;
                panels.changed = rebuild = true;
            },
            panels.layout.rulers, true, 16);
        icon(
            223, DocTabs, {b.w - 34, 1, 31, 28}, Glyph::Focus, keys.hint("layout.focus_canvas_tab_to_return"),
            [this] {
                hide_panels = true;
                rebuild = true;
            },
            false, true, 16);
        b.y += line;
        b.h -= line;
    }
    canvas_is_root = !document_parent;
    canvas_input = b;
    if (panels.layout.rulers && !panels.layout.liquid && !hide_panels && b.h > 80 && b.w > 80)
        canvas_input = {b.x + 17, b.y + 17, b.w - 17, b.h - 17};
    position_paper(canvas_input);
    // The root has a full-window paint and damage extent. Children and input
    // use only the uncovered rectangle, so controls retain hit priority.
    Widget canvas{Canvas, 0, Kind::Canvas, b};
    if (canvas_is_root) {
        canvas.z = -3;
        canvas.paint_extent = scene().viewport();
    }
    canvas.accepts_trackpad = true;
    canvas.local_contact_damage = true;
    canvas.accessible_name = tr("touch.paper");
    if (!paper.empty()) {
        auto visible = paper_transform.bounds(paper);
        visible.x -= b.x;
        visible.y -= b.y;
        canvas.accessible_content = visible;
    }
    canvas.paint = [this, root = canvas_is_root](auto& p, Box r) {
        const bool rulers = panels.layout.rulers && !panels.layout.liquid && !hide_panels && r.h > 80 && r.w > 80;
        auto view = r;
        if (rulers) {
            view.x += 17;
            view.y += 17;
            view.w -= 17;
            view.h -= 17;
        }
        auto clip = p.clipped(root ? scene().viewport() : view);
        paint(clip, view);
        if (rulers)
            draw_rulers(p, r);
    };
    canvas.context_menu = panels.layout.liquid && !free_transform;
    canvas.on_event = [this](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Context && panels.layout.liquid && !motion && !gesture) {
            show_ring(0, e.position, RingKind::Add);
            return;
        }
        if (e.type == ui::Input::Down)
            timeline_focus = false;
        pointer(e);
    };
    put(std::move(canvas));
    if (canvas_size)
        canvas_size_controls(b);
    else if (free_transform)
        transform_controls(b);
    if (point_path && !free_transform)
        path_controls(b);
    if (polygon_pending() && !free_transform && b.w >= 200 && b.h >= 80) {
        const auto x = (b.w - 194.f) / 2;
        button(24661, Canvas, {x, b.h - 38, 74, 32}, tr("correction.back"), [this] { back_polygon(); });
        button(
            24662, Canvas, {x + 78, b.h - 38, 116, 32}, tr("correction.finish"), [this] { finish_polygon(); }, true,
            true, tr("correction.guidance"));
    }
    if (progress && !inline_progress && !panels.layout.liquid && b.w > 118 && b.h > 56) {
        const auto width = std::min(188.f, b.w - 24);
        canvas_completion(
            0, {b.x + b.w - width - 8, b.y + (panels.layout.rulers && !hide_panels ? 21.f : 6.f), width, 32});
    }
}
void App::draw_rulers(ui::Painter& p, Box r) {
    auto c = ui::palette(scene().theme());
    p.box({r.x, r.y, r.w, 17}, c.panel);
    p.box({r.x, r.y, 17, r.h}, c.panel);
    if (!project.active_id() || project.blank() || paper.empty())
        return;
    const double s = paper.w / project.active().document->data.base.width();
    if (!(s > 0))
        return;
    double major = std::pow(10., std::floor(std::log10(60 / s)));
    if (major * s < 30)
        major *= 5;
    else if (major * s < 60)
        major *= 2;
    const auto step = major * s / 5;
    for (auto horizontal : {true, false}) {
        const auto origin = horizontal ? paper.x : paper.y;
        const auto begin = horizontal ? r.x : r.y, end = begin + (horizontal ? r.w : r.h);
        const double first = std::ceil((begin + 17 - origin) / step);
        for (int i = 0; i <= int(std::ceil((end - begin) / step)); ++i) {
            double tick = first + i;
            float v = float(origin + tick * step);
            if (v > end)
                break;
            bool big = std::fmod(tick, 5) == 0;
            float h = big ? 7.f : 3.f;
            p.box(horizontal ? Box{v, r.y + 17 - h, 1, h} : Box{r.x + 17 - h, v, h, 1}, c.secondary);
            if (big && horizontal)
                p.text({v + 3, r.y, 54, 14}, std::to_string(std::llround(tick * major / 5)), c.secondary, 10);
        }
    }
}
void App::layout() {
    cel_targets.clear();
    if (scene().contains(ClipFolderList) && file_view.open)
        file_view.clip_scroll = scene().scroll_y(ClipFolderList);
    if (cut.preset && cut.preset->draft && scene().contains(39720))
        cut.preset->draft->scroll = scene().scroll_y(39720);
    poll_display();
    observe_edits();
    reconcile_documents();
    update_caption();
    auto& s = scene();
    const auto v = s.viewport();
    if (point_path && !point_current())
        cancel_helpers();
    if (!polygon_pending() && !point_path)
        cancel();
    if (s.contains(24810))
        display_scroll = s.scroll_y(24810);
    if (s.contains(14654))
        liquid.gesture_scroll = s.scroll_y(14654);
    if (s.contains(28840))
        registration_scroll = s.scroll_y(28840);
    if (cut.page == CutPage::Single && s.contains(15943) && s.contains(15903))
        cut.paper.scroll = s.scroll_y(15903);
    if (cut.films.open && s.contains(24837))
        cut.films.scroll = s.scroll_y(24837);
    if (stage_editor && s.contains(StagePose))
        stage_editor->scroll = s.scroll_y(StagePose);
    if (stage_selector && s.contains(StageListLeft) && s.contains(StageListRight)) {
        stage_selector->left = s.scroll_y(StageListLeft);
        stage_selector->right = s.scroll_y(StageListRight);
    }
    filter_scroll();
    if (movie_dialog.visible && s.contains(23602))
        movie_dialog.scroll = s.scroll_y(23602);
    if (track_popover && s.contains(TrackFlyoutScroll))
        track_popover->scroll = s.scroll_y(TrackFlyoutScroll);
    if (finishing.visible && scene().contains(23802))
        finishing.scroll = scene().scroll_y(23802);
    if (auto* names = pending_rename(); names && scene().contains(RenameScroll))
        names->scroll = scene().scroll_y(RenameScroll);
    capture_scrolls();
    panels.replaced = false;
    film_drop.reset();
    light_drop_targets.clear();
    table_gaps.clear();
    deck_surfaces.clear();
    film_hints.clear();
    capture_file_scrolls();
    detach_reference_views();
    class_targets.clear();
    moving_box.reset();
    shelf_targets.clear();
    shelf_hover = {};
    sample_queue.clear();
    panels.controls.clear();
    panels.scrolls.clear();
    panels.tab_handles.clear();
    panels.split_handles.clear();
    panels.corners.clear();
    panels.menus.clear();
    panels.building = panels.floating = 0;
    if (s.contains(21011))
        home.scroll = s.scroll_y(21011);
    dynamic_id = DynamicStart;
    s.clear();
    // Scene IDs can be reused for menus on Home or controls in the
    // regular workspace. Retire all per-layout bindings with their scene,
    // even when the next layout will not build any compact controls.
    liquid.handles.clear();
    liquid.pages.handles.clear();
    liquid.panel_frames.clear();
    for (auto& [view, _] : liquid.panel_homes)
        if (!panels.layout.orbs.contains(view) || !panels.layout.orbs.at(view).open)
            liquid.windows.forget(view);
    liquid.panel_homes.clear();
    liquid.strips.clear();
    liquid.resizing = 0;
    liquid.satellites.clear();
    liquid.modifiers.controls.clear();
    liquid.modifiers.overlay = 0;
    for (auto& [_, wheel] : liquid.wheels)
        wheel.overlay = 0;
    liquid.arcs.clear();
    for (auto& [_, w] : liquid.switches)
        w->widget = 0;
#ifdef RETAS_MOBILE
    // A phone in portrait can have fewer than 480 logical points across.
    const bool too_small = v.w < 300 || v.h < 300;
#else
    const bool too_small = v.w < 480 || v.h < 360;
#endif
    if (panels.layout.liquid || home.visible || too_small) {
        window->panel_windows({});
        std::erase_if(surface_colors, [](auto& entry) { return entry.first != 0; });
        panels.detached.clear();
    }
    paper = {};
    if (too_small) {
        label(99, 0, v, tr("layout.enlarge_the_window_to_show_the_workspace"), 14, Align::Center);
        return;
    }
    sync_inspection();
#ifdef RETAS_MOBILE
    if (!home.visible && liquid.borderless != panels.layout.liquid) {
        liquid.borderless = panels.layout.liquid;
        window->show_decorations(!liquid.borderless);
    }
#endif
#if defined(__APPLE__) && !defined(RETAS_MOBILE)
    const float menu_height = 0;
#elif defined(RETAS_MOBILE)
    const float menu_height = home.visible || (!panels.layout.liquid && !hide_panels) ? 29.f : 0.f;
#else
    const float menu_height = home.visible || (panels.layout.liquid ? liquid.menu : !hide_panels) ? 29.f : 0.f;
#endif
    const auto area = workspace_area(v, window->safe_area(), menu_height);
#ifdef RETAS_MOBILE
    // Use the same inset snapshot as the menu bar, including after a rotation.
    s.set_popup_area(area.content.empty() ? area.safe : area.content);
#endif
    // Draw the rim all the way to the physical window edge. Popup lists
    // and the menu bar still use their inset layout and do not cover cutouts.
#ifdef RETAS_MOBILE
    liquid.walls = panels.layout.liquid && !home.visible ? v : area.safe;
#else
    liquid.walls = area.safe;
#endif
    liquid.safe = liquid.walls.inset(12);
    if (!home.visible && panels.layout.liquid && menu_height) {
        liquid.safe.y += menu_height;
        liquid.safe.h -= menu_height;
    }
    if (wallpaper.image && appearance.opacity) {
        Widget backdrop{dynamic_id++, 0, Kind::Group, v, -5};
        backdrop.hit_test = [](auto, auto) { return false; };
        backdrop.paint = [this](auto& p, Box bounds) { paint_background(p, bounds, home.visible ? .35f : 1.f); };
        put(std::move(backdrop));
    }
    if (home.visible && file_view.standalone) {
        file_workspace(area.content.inset(5));
    } else if (home.visible) {
        home_page(area.content);
    } else if (panels.layout.liquid) {
        liquid_workspace(v);
        if (!liquid.menu && !motion)
            compact_exit();
    } else {
        dock_workspace(area.dock);
        const auto left = area.safe.x, right = left + area.safe.w, bottom = area.safe.y + area.safe.h;
        // Each cluster sits above the full-window canvas. The gaps reveal
        // the artwork and do not intercept a pointer.
        const float y = bottom - 31, h = 29;
        auto capsule = [&](float x, float end) {
            if (end - x < 18)
                return;
            Widget item{dynamic_id++, 0, Kind::Canvas, {x, y, end - x, h}, -2};
            item.hit_test = [](auto, auto) { return false; };
            item.paint = [this](auto& p, Box r) { p.capsule(r, ui::palette(scene().theme()).panel); };
            put(std::move(item));
        };
        building_status = true;
        const auto width = area.safe.w;
        const bool full = width >= 940, cache = width >= 650, memory = width >= 465;
        const float gap = 6, left_begin = left + 5;
        float end = right - 5;
        const float zoom_x = end - (full ? 195.f : 127.f);
        capsule(zoom_x, end);
        if (zoom_x >= left_begin + 58)
            label(ZoomLabel, 0, {zoom_x + 4, y + 1, 46, 27}, "", 12, Align::Right);
        if (full)
            label(221, 0, {zoom_x + 53, y + 1, 63, 27}, std::string(window->driver()), 12, Align::Center);
        if (hide_panels)
            icon(
                229, 0, {end - 70, y + 1, 32, 27}, Glyph::Focus, keys.hint("layout.show_panels_tab"),
                [this] {
                    hide_panels = false;
                    rebuild = true;
                },
                true, true, 16);
        else
            icon(
                228, 0, {end - 70, y + 1, 32, 27}, Glyph::Keyboard, tr("key_manager.shortcuts"),
                [this] { open_shortcuts(); }, false, true, 17);
        icon(
            Manager, 0, {end - 37, y + 1, 33, 27}, Glyph::Layout, tr("layout.manage_layout_restore_panels"),
            [this] { open_workspace(); }, panels.manager, true, 17);
        end = zoom_x - gap;
        auto usage = [this] { modal_previews = rebuild = true; };
        if (cache) {
            const float x = end - 178;
            capsule(x, end);
            button(Progress, 0, {x + 4, y + 2, 170, 25}, preview_progress(), usage, modal_previews, true,
                   tr("layout.see_full_images_thumbnails_and_pixel_memory_usage"));
            end = x - gap;
        } else if (width >= 318) {
            capsule(end - 36, end);
            icon(232, 0, {end - 34, y + 1, 32, 27}, Glyph::Info, tr("previews.preview_cache"), usage, modal_previews,
                 true, 17);
            end -= 36 + gap;
        }
        if (full) {
            const auto x = end - 175;
            capsule(x, end);
            icon(
                230, 0, {x + 4, y + 1, 29, 27}, Glyph::Palette, tr("icc.settings"), [this] { open_color_panel(); },
                profile.preview, true, 17);
            icon(
                224, 0, {x + 34, y + 1, 29, 27}, Glyph::LeftFlip, tr("layout.mirror_view_horizontally"),
                [this] { mirror(true); }, flip_x, true, 16);
            icon(
                225, 0, {x + 64, y + 1, 29, 27}, Glyph::UpFlip, tr("layout.mirror_view_vertically"),
                [this] { mirror(false); }, flip_y, true, 16);
            icon(
                226, 0, {x + 94, y + 1, 29, 27}, Glyph::Rotate, tr("layout.reset_view_rotation"), [this] { rotate(0); },
                false, true, 16);
            label(227, 0, {x + 124, y + 1, 47, 27}, std::to_string(int(std::round(angle))) + "°", 12, Align::Center);
            end = x - gap;
        }
        if (memory) {
            const auto x = end - 127;
            capsule(x, end);
            button(
                MemoryUsage, 0, {x + 4, y + 2, 119, 25}, memory_text(), [this] { show_panel(Panel::Tasks); }, false,
                true, tr("memory.tip"));
            end = x - gap;
        }
        const float step = std::clamp((end - left_begin - 8) / 3, 18.f, 34.f);
        capsule(left_begin, left_begin + 3 * step + 8);
        auto item = [&](int i) { return Box{left_begin + 4 + i * step, y + 1, step, 27}; };
        icon(
            HomeButton, 0, item(0), Glyph::Home, tr("home.return"), [this] { show_home(); }, false, !opening.valid(),
            17);
        icon(
            ProjectMenu, 0, item(1), Glyph::Folder, tr("cut.project"), [this] { cut_page(CutPage::Menu); }, false, true,
            17);
        icon(3560, 0, item(2), Glyph::Add, tr("dock.add_panel"), [this] { open_workspace(); }, false, true, 17);
        auto x = left_begin + 3 * step + 8 + gap;
        if (project_serial && !project.source_path().empty() && end - x > 217) {
            const auto target = write_destination();
            const auto name = project.packed() || project.clip_file() || project.spider_file()
                                  ? utf8(target.filename())
                                  : tr(project.working_cut() ? "save.folder" : "save.separate");
            const auto span = std::min(162.f, (end - x) * .43f);
            capsule(x, x + span);
            button(
                18451, 0, {x + 4, y + 2, span - 8, 25}, name, [this] { show_panel(Panel::Tasks); }, false, true,
                tr("save.target") + "  ·  " + utf8(target));
            x += span + gap;
        }
        if (end > x + 38) {
            const float span = std::min(522.f, end - x);
            const auto info = Box{x, y, span, h};
            Widget notice{dynamic_id++, 0, Kind::Canvas, info, -2};
            notice.hit_test = [](auto, auto) { return false; };
            notice.paint = [this](auto& p, Box b) {
                if (!status.empty())
                    p.capsule(b, ui::palette(scene().theme()).panel);
            };
            put(std::move(notice));
            label(Info, 0, {x + 10, y + 1, span - 20, 27}, status, 12);
        }
        building_status = false;
    }
#if defined(__APPLE__) && !defined(RETAS_MOBILE)
    if (opts.capture.empty())
        update_menus();
#else
    if (menu_height > 0)
        update_menus();
#endif
    std::erase_if(gallery.images, [&](auto& row) {
        return std::ranges::none_of(panels.layout.panels, [&](auto& pair) {
            auto& view = pair.second;
            return view.kind == Panel::Subview && view.subview_mode == SubviewMode::Picture &&
                   view.image_id == row.first && panels.control(pair.first, SubviewImage) &&
                   (!browsers.contains(pair.first) || [&] {
                       const auto& browser = browsers.at(pair.first);
                       return browser.file.empty() && !browser.layer &&
                              (!browser.scrub || !browser.scrub->last || !browser.scrub->error.empty());
                   }());
        });
    });
    save_notice(v);
    film_ghosts();
    if (liquid.ring)
        ring_overlay();
    if (popup_view &&
        (replace_exposures || revisions.assignment || revisions.track_edit || file_view.modal() || finishing.visible ||
         movie_dialog.visible || image_export || timing_options || printer.visible || media_open || replacement ||
         modal_references || modal_plugins || shortcuts_open || motion_options || modal_report || modal_assignment ||
         modal_mapping || modal_previews || modal_settings || panels.manager))
        close_popup_panel();
    if (save_warning != SaveWarning::Closed && !save_error.empty() && !dialog && !cut.visible() && !modal_settings &&
        !settings_prompt && !configuration && !motion && !opening.valid() && !gesture && !helper_drag && !dragging &&
        !popup_view && !shortcuts_open && !file_view.modal())
        save_problem(v);
    else if (shelf_creation)
        shelf_creation_modal(v);
    else if (browser_editor)
        browser_settings(v);
    else if (image_export)
        image_export_panel(v);
    else if (export_rename)
        rename_editor(v);
    else if (mask_picker)
        mask_dialog(v);
    else if (liquid.pager_settings)
        pager_settings(v);
    else if (cut.visible())
        cut_dialog(v);
    else if (light_editor)
        light_preferences(v);
    else if (alignment)
        alignment_dialog(v);
    else if (xview.dialog && xview.cue)
        cue_dialog(v);
    else if (xview.dialog)
        sheet_fill_dialog(v);
    else if (liquid.settings)
        liquid_settings(v);
    else if (modal_color)
        color_panel(v);
    else if (popup_view)
        popup_panel(v);
    else if (replacement)
        replace_dialog(v);
    else if (printer.visible)
        print_dialog(v);
    else if (media_open)
        media_dialog(v);
    else if (replace_exposures)
        timing_replace_dialog(v);
    else if (revisions.assignment && !home.visible)
        version_assignment_dialog(v);
    else if (revisions.track_edit && !home.visible)
        track_role_dialog(v);
    else if (file_view.modal() && (!home.visible || file_view.standalone))
        file_editor(v);
    else if (movie_dialog.visible)
        movie_panel(v);
    else if (finishing.visible)
        finish_panel(v);
    else if (timing_options) {
        if (!track_popover || !track_popover->from_settings)
            timing_settings(v);
    } else if (motion_options)
        motion_panel(v);
    else if (panels.manager)
        workspace_dialog(v);
    else if (panels.menu_view)
        panel_dialog(v);
    else if (shortcuts_open)
        shortcut_panel(v);
    else if (modal_previews)
        preview_panel(v);
    else if (modal_controls)
        controls_panel(v);
    else if (modal_plugins)
        extension_panel(v);
    else if (brush_book.picker)
        local_tools(v);
    else if (brush_editor)
        brush_panel(v);
    else if (calibration)
        pressure_panel(v);
    else if (modal_settings)
        preferences(v);
    else if (modal_report)
        report_panel(v);
    else if (modal_assignment)
        assignment_panel(v);
    else if (modal_mapping)
        mapping_panel(v);
    else if (modal_references)
        reference_panel(v);
    if (track_popover)
        track_preview_panel();
    if (stage_selector)
        stage_select_panel();
    if (stage_editor)
        stage_panel();
    if (configuration)
        configuration->panel(*this, v);
    if (settings_prompt)
        settings_overlay(v);
    if (filter_editor)
        filter_panel(v);
    if (choosing_color)
        color_chooser(v);
    if (image_chooser)
        image_chooser_panel();
}
}  // namespace retas::studio
