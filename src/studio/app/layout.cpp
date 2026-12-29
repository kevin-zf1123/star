#include "app.hpp"
#ifndef RETAS_MOBILE
#include "plugin_store.hpp"
#endif
#include "studio_design.hpp"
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
void App::select_field_text(Id id) {
    auto& s = scene();
    s.focus(id);
    if (s.focused() != id || s.get(id).kind != Kind::TextField)
        return;
    ui::Event select{ui::Input::KeyDown, ui::Device::Keyboard};
    select.key = ui::Key('A');
    select.modifiers = ui::Control;
    select.surface = s.surface_of(id);
    s.dispatch(select);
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
        widget.monochrome_ink = true;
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
                    local != 20740 && local != 842 && local != SubviewSheetBox + 2 &&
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
                if (e.type == ui::Input::Blur && stepped_field && stepped_field->widget == id) {
                    // Scene::clear blurs the old widget after removing it. This
                    // is a relayout, not a request to commit or leave the field.
                    if (!s.contains(id))
                        return;
                    stepped_field.reset();
                }
                if (e.type == ui::Input::KeyDown && (e.key == ui::Key::Up || e.key == ui::Key::Down) &&
                    s.focused() == id && s.get(id).kind == Kind::TextField)
                    stepped_field = SteppedField{id, view, local, s.modal(), project_serial, s.get(id).accessible_name};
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
    w.radius = ui::design::radius.pill(r.w, r.h);
    w.paint = [this, enabled, selected, image, size, status_icon = building_status](auto& p, auto r) {
        auto c = ui::palette(scene().theme());
        auto ink = selected ? c.on_accent : status_icon ? ui::caption_ink(scene().theme()) : c.ink;
        if (!enabled)
            ink.a = ui::design::interaction.disabled_alpha;
        if (image == Glyph::Play)
            playback_icon(p, r, ink, size);
        else
            glyph(p, r, image, ink, size);
    };
    w.on_event = [action = std::move(action)](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Action)
            action();
    };
    put(std::move(w));
    if (image == Glyph::Play)
        paper_loop.controls.push_back(panels.building ? panels.control(panels.building, id).value() : id);
}
void App::label(Id id, Id parent, Box b, std::string text, float size, Align align) {
    Widget w{id, parent, Kind::Label, b, 0, std::move(text)};
    w.font_size = size;
    if (size >= ui::design::type.heading.size)
        w.font_weight = ui::design::Weight::Emphasis;
    w.align = align;
    put(std::move(w));
}
void App::button(Id id, Id parent, Box b, std::string text, std::function<void()> fn, bool selected, bool enabled,
                 std::string tip) {
    Widget w{id, parent, Kind::Button, b, 0, std::move(text)};
    w.tip = std::move(tip);
    w.selected = selected;
    w.enabled = enabled;
    w.on_event = [fn = std::move(fn)](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Action)
            fn();
    };
    put(std::move(w));
}
void App::slider(Id id, Id parent, Box b, double lo, double hi, double v, std::function<void(double)> fn,
                 bool enabled) {
    Widget w{id, parent, Kind::Slider, b};
    w.enabled = enabled;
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
                   std::function<void(std::size_t)> fn, bool flip_choices, bool enabled) {
    Widget w{id, parent, Kind::Dropdown, b};
    w.flip_choices = flip_choices;
    w.items = std::move(items);
    w.value = double(v);
    w.enabled = enabled && !w.items.empty();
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
    const float x = ui::design::space.inset;
    const float span = std::max(1.f, width - x * 2);
    const auto row = chrome::controls.row;
    if (c.kind == RETAS_SLIDER) {
        const auto face = ui::design::type.caption;
        label(id++, parent, {x, y, span, face.line}, c.label, face.size);
        y += face.line + ui::design::space.micro;
        slider(id++, parent, {x, y, span, row}, c.minimum, c.maximum, c.value, invoke);
    } else if (c.kind == RETAS_DROPDOWN) {
        dropdown(id++, parent, {x, y, span, row}, c.items, std::size_t(c.value), invoke);
    } else {
        button(id++, parent, {x, y, span, row}, c.label, [invoke] { invoke(0); }, false, true, c.tip);
    }
    y += row + ui::design::space.small;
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
    command_strip(BarTarget::Main, PanelScroll, {0, 0, b.w, b.h});
}
void App::tools(Box b) {
#ifndef RETAS_MOBILE
    if (sdk_replace("star.panel.tools")) {
        float y = 4;
        sdk_controls("star.panel.tools", ToolsBody, y, b.w);
        scroll_panel(ToolsBody, y + 4);
        return;
    }
#endif
    constexpr int count = 23;
    const bool compact = panels.layout.panels.at(panels.building).compact;
    const auto preferred = std::clamp((b.h - 51) / float(count) - 1, chrome::workspace.status_height,
                                      chrome::regular.tool + ui::design::space.micro);
    const float step = compact                                         ? chrome::dense.tool
                       : chrome::density == ui::design::Density::Touch ? chrome::touch.tool
                                                                       : preferred;
    const int cols = ui::design::grid(b.w - ui::design::space.small, step, 0).columns;
    const float x = (b.w - step * cols) * .5f;
    float y = ui::design::space.tight;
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
#ifndef RETAS_MOBILE
    sdk_controls("star.panel.tools", ToolsBody, y, b.w);
#endif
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
        constexpr float line = chrome::regular.row;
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
                tab.font_size = ui::design::type.caption.size;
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
#ifndef RETAS_MOBILE
    sdk_preferences_scrolled();
    if (extension_manager)
        extension_manager->visible_scroll(*this);
#endif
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
    if (stepped_field && stepped_field->widget != s.focused())
        stepped_field.reset();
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
    if (fill_dialog && s.contains(41301))
        fill_dialog->scroll = s.scroll_y(41301);
    if (command_ui.editor && s.contains(41124))
        command_ui.editor->scroll = s.scroll_y(41124);
    if (command_ui.group && s.contains(41141))
        command_ui.group->scroll = s.scroll_y(41141);
    command_ui.launcher.root = command_ui.group_root = 0;
    command_ui.rails.clear();
    command_ui.menus.clear();
    command_ui.actions.clear();
    command_ui.indexed = false;
    paper_loop.controls.clear();
    panels.controls.clear();
    panels.scrolls.clear();
    panels.tab_handles.clear();
    panels.split_handles.clear();
    panels.corners.clear();
    panels.menus.clear();
    panels.building = panels.floating = 0;
    if (home.visible && s.contains(Home::actions))
        home.action_scroll = s.scroll_y(Home::actions);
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
    liquid.arc_locks.clear();
    for (auto& [_, w] : liquid.switches)
        w->widget = 0;
    s.set_density(chrome::density);
    const bool too_small = v.w < chrome::minimum.x || v.h < chrome::minimum.y;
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
    const bool compact = !home.visible && panels.layout.liquid;
    if (liquid.borderless != compact) {
        liquid.borderless = compact;
        window->show_decorations(!liquid.borderless);
    }
#if defined(__APPLE__) && !defined(RETAS_MOBILE)
    const float menu_height = 0;
#else
    const bool show_menu = home.visible || (compact ? liquid.menu : !hide_panels);
    const auto header = window->title_menu(show_menu && !compact ? menu_width() : 0);
    const float menu_height = show_menu && header.empty() ? chrome::workspace.status_height : 0.f;
#endif
    const auto area = workspace_area(v, window->safe_area(), menu_height);
#ifdef RETAS_MOBILE
    // Use the same inset snapshot as the menu bar, including after a rotation.
    s.set_popup_area(area.content.empty() ? area.safe : area.content);
#endif
    // Draw the rim all the way to the physical window edge. Popup lists
    // and the menu bar still use their inset layout and do not cover cutouts.
    liquid.walls = compact ? v : area.safe;
    liquid.safe = liquid.walls.inset(chrome::workspace.safe_inset);
    if (!home.visible && panels.layout.liquid && menu_height)
        liquid.safe = area.content.inset(chrome::workspace.safe_inset);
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
        const float h = chrome::workspace.status_height, y = bottom - h - ui::design::space.micro;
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
        const bool full = width >= chrome::workspace.full_status;
        const bool cache = width >= chrome::workspace.cache_status;
        const bool memory = width >= chrome::workspace.memory_status;
        const float gap = ui::design::space.small, left_begin = left + 5;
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
        } else if (width >= chrome::workspace.mini_status) {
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
#ifndef RETAS_MOBILE
        for (auto& entry : plugins.contributions()) {
            if (entry.slot != "star.workspace.statusbar" || (entry.command.empty() && entry.kind != "button") ||
                end - x < 170)
                continue;
            button(dynamic_id++, 0, {x, y + 2, 102, 25}, entry.title, [this, entry] { sdk_command(entry); });
            x += 106;
        }
#endif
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
    if (!home.visible)
        command_overlay(area.content);
    else if (command_ui.editor || command_ui.group || command_ui.drag)
        command_ui = {};
#if defined(__APPLE__) && !defined(RETAS_MOBILE)
    if (opts.capture.empty())
        update_menus(area.safe);
#else
    if (show_menu)
        update_menus(header.empty() ? Box{area.safe.x, area.safe.y + 1, area.safe.w, menu_height - 2} : header);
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
    else if (fill_dialog)
        area_fill_panel(v);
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
    else if (xview.dialog && xview.track_name)
        track_name_dialog(v);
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
#ifndef RETAS_MOBILE
    if (sdk_filter)
        sdk_filter_panel(v);
    else if (sdk_timing)
        sdk_timing_panel(v);
    else if (sdk_form)
        sdk_form_panel(v);
#endif
    if (choosing_color)
        color_chooser(v);
    if (image_chooser)
        image_chooser_panel();
    // Panel-local IDs survive rebuilding and may map to a different scene ID
    // when two copies of the same panel are open.
    if (stepped_field) {
        auto& field = *stepped_field;
        auto id = field.panel ? panels.control(field.panel, field.local).value_or(0) : field.local;
        if (!s.focused() && s.modal() == field.modal && field.project == project_serial && id && s.contains(id) &&
            s.get(id).kind == Kind::TextField && s.get(id).enabled && s.get(id).accessible_name == field.name) {
            field.widget = id;
            s.focus(id);
        } else
            stepped_field.reset();
    }
}
}  // namespace retas::studio
