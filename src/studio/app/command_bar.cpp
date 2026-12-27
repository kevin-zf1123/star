#include "app.hpp"
#include "studio_design.hpp"
#include "tool_palette.hpp"
#include "filter_icons.hpp"
#include <cstdio>
#include <set>
#include <algorithm>
#include <cmath>

namespace retas::studio {
const BarItems& bar_defaults(BarTarget target) {
    using enum BarKind;
    static const BarItems main{{Action, "FILE_NEW_CUTFOLDER"},
                               {Action, "FILE_OPEN_CUTFOLDER"},
                               {Action, "FILE_OPEN_CEL"},
                               {Action, "FILE_SAVE"},
                               {Action, "FILE_SAVEAS"},
                               {Action, "STUDIO_CLOSE_CUT"},
                               BarItem::divider(),
                               {Action, "EDIT_UNDO"},
                               {Action, "EDIT_REDO"},
                               {Action, "STUDIO_NEW_SHADOW"},
                               BarItem::divider(),
                               {Action, "EDIT_PLUGIN_MANAGER"},
                               {Action, "STUDIO_SHORTCUTS"},
                               {Action, "EDIT_PREFERENCE"},
                               {Action, "STUDIO_COMPACT"},
                               {Action, "STUDIO_LAYOUT"}};
    static const BarItems selection{{Action, "EDIT_DESELECT"},
                                    {Action, "EDIT_SELECTINVERT"},
                                    {Action, "EDIT_CLEAR"},
                                    BarItem::divider(),
                                    {Action, "EDIT_CUT"},
                                    {Action, "EDIT_COPY"},
                                    {Action, "EDIT_PASTE"},
                                    {Action, "STUDIO_FREE_TRANSFORM"},
                                    BarItem::divider(),
                                    {Action, "EDIT_FILL_AREA"},
                                    {Action, "EDIT_ADVANCED_FILL"}};
    return target == BarTarget::Main ? main : selection;
}

namespace {
using ui::Id;
using ui::Kind;
using ui::Widget;
using ui::Input;
using Box = ui::Rect;
using State = BarInteraction;
constexpr auto none = State::none;
using namespace std::chrono_literals;

// Menu entries are workspace-independent commands. File paths and live
// project, track and sheet IDs must never become portable toolbar actions.
bool portable(std::string_view key) {
    return !key.empty() && !key.starts_with("RECENT/") && !key.starts_with("PROJECT/") &&
           !key.starts_with("TIMELINE/") && !key.starts_with("WORKSPACE/") && !key.starts_with("UNGROUP/") &&
           !key.starts_with("SUB/");
}
std::string color_title(unsigned rgb) {
    char text[48];
    std::snprintf(text, sizeof(text), "R %u   G %u   B %u", rgb >> 16, (rgb >> 8) & 255, rgb & 255);
    return text;
}
Id widget_id(App& app, Id id) {
    return app.panels.building ? app.panels.control(app.panels.building, id).value() : id;
}
Id window_of(const ui::Scene& scene, Id widget) {
    while (widget && scene.contains(widget)) {
        const auto& w = scene.get(widget);
        if (!w.parent)
            return w.surface;
        widget = w.parent;
    }
    return 0;
}
unsigned category(std::string_view key) {
    if (key.starts_with("POPUP/"))
        return 1;
    if (key.starts_with("OPTION_"))
        return 2;
    if (key.starts_with("AUTO_"))
        return 4;
    return 0;
}
Glyph symbol_for(std::string_view key) {
    using enum Glyph;
    static const std::map<std::string_view, Glyph> symbols = {{"FILE_NEW_CUTFOLDER", New},
                                                              {"FILE_NEW_CEL", New},
                                                              {"FILE_OPEN_CUTFOLDER", Folder},
                                                              {"FILE_OPEN_CEL", File},
                                                              {"FILE_SAVE", Save},
                                                              {"FILE_SAVEAS", SaveAs},
                                                              {"STUDIO_CLOSE_CUT", CloseProject},
                                                              {"EDIT_UNDO", Undo},
                                                              {"EDIT_REDO", Redo},
                                                              {"STUDIO_NEW_SHADOW", ShadowLayer},
                                                              {"EDIT_PLUGIN_MANAGER", Plugin},
                                                              {"STUDIO_SHORTCUTS", Keyboard},
                                                              {"EDIT_PREFERENCE", Settings},
                                                              {"STUDIO_COMPACT", Focus},
                                                              {"STUDIO_FOCUS", Focus},
                                                              {"STUDIO_LAYOUT", Layout},
                                                              {"EDIT_DESELECT", Deselect},
                                                              {"EDIT_SELECTINVERT", InvertArea},
                                                              {"EDIT_SELECTALL", SelectPage},
                                                              {"EDIT_CUT", Scissors},
                                                              {"EDIT_COPY", CommandCopy},
                                                              {"EDIT_PASTE", PasteImage},
                                                              {"EDIT_CLEAR", Eraser},
                                                              {"EDIT_SELECTPASTE", PasteImage},
                                                              {"STUDIO_FREE_TRANSFORM", Transform},
                                                              {"EDIT_FILL_AREA", Bucket},
                                                              {"EDIT_ADVANCED_FILL", FillArea},
                                                              {"STUDIO_COMMAND_BAR", CommandBar},
                                                              {"STUDIO_SELECTION_BAR", CommandBar},
                                                              {"STUDIO_SELECTION_SETTINGS", Settings},
                                                              {"SCORE_MOTIONCHECK", Play},
                                                              {"STUDIO_PLAY_PAUSE", Play},
                                                              {"SCORE_MOTIONCHECK_SETTING", TunePlayback},
                                                              {"STUDIO_ONION", Onion},
                                                              {"VIEW_WHOLE", Fit},
                                                              {"VIEW_REVERSE_VERT", UpFlip},
                                                              {"VIEW_REVERSE_HORZ", LeftFlip},
                                                              {"VIEW_ROTATE_0", Reset},
                                                              {"VIEW_ZOOMIN", Zoom},
                                                              {"VIEW_ZOOMOUT", Zoom},
                                                              {"STUDIO_XSHEET", Sheet},
                                                              {"STUDIO_TIMELINE", Timeline},
                                                              {"STUDIO_MEDIA", Movie},
                                                              {"STUDIO_TASKS", TaskList},
                                                              {"STUDIO_NEW_RASTER", Layers},
                                                              {"CEL_LAYER_NEW", Layers},
                                                              {"CEL_PLANE_NEW", PlaneStack},
                                                              {"CEL_LAYER_DELETE", Remove},
                                                              {"CEL_PLANE_DELETE", Remove},
                                                              {"STUDIO_NEW_CLIPBOARD", PasteImage},
                                                              {"STUDIO_QUICK_DRAFT", DraftLayer},
                                                              {"STUDIO_NEW_TIMELINE", Timeline},
                                                              {"STUDIO_ADD_DRAWING", AddCel},
                                                              {"STUDIO_NEW_VIEW", DocumentView},
                                                              {"STUDIO_FLOAT_VIEW", Float},
                                                              {"STUDIO_LAYER", Layers},
                                                              {"STUDIO_PLANE", PlaneStack},
                                                              {"STUDIO_HOME", Home},
                                                              {"STUDIO_FILES", Folder},
                                                              {"STUDIO_MODIFIERS", Keyboard},
                                                              {"STUDIO_COLOR", Palette},
                                                              {"STUDIO_PRESSURE", PressureResponse},
                                                              {"STUDIO_BRUSHES", BrushSet},
                                                              {"STUDIO_TOOL_IO", Wrench},
                                                              {"OPTION_SMALLER", Width},
                                                              {"OPTION_LARGER", Width},
                                                              {"OPTION_PRESSURE", PressureResponse},
                                                              {"OPTION_COLOR_PREVIOUS", Palette},
                                                              {"STUDIO_REGISTER_LIGHT", AddLight},
                                                              {"STUDIO_OPEN_LIGHT", Light},
                                                              {"STUDIO_LIGHT_TRANSFORM", LightMove},
                                                              {"STUDIO_DISPLAY_FILM", Film},
                                                              {"STUDIO_ANIMATION_PAPER", Ruler},
                                                              {"STUDIO_RECALL_WINDOWS", Dock},
                                                              {"FILTER_DUST", Dust},
                                                              {"FILE_PRINT", PrintSheet},
                                                              {"STUDIO_COMPLETE", Check},
                                                              {"STUDIO_CANVAS_SIZE", ReelSize},
                                                              {"STUDIO_ALL_CANVAS_SIZES", ReelSize}};
    if (auto i = symbols.find(key); i != symbols.end())
        return i->second;
    if (key.starts_with("SHOW/") || key.starts_with("ADD/") || key.starts_with("POPUP/"))
        for (auto& panel : panel_types())
            if (key.substr(key.find('/') + 1) == panel.key)
                return symbol(panel.kind);
    if (key.find("PREV") != key.npos || key.find("_FIRST") != key.npos)
        return Back;
    if (key.find("NEXT") != key.npos || key.find("_LAST") != key.npos)
        return Forward;
    if (key.find("LIGHT") != key.npos)
        return Light;
    if (key.find("SAVE") != key.npos)
        return SaveAs;
    if (key.find("ROTATE") != key.npos)
        return Rotate;
    if (key.find("OPACITY") != key.npos)
        return Opacity;
    if (key.find("ERASE") != key.npos)
        return Eraser;
    if (key.find("SHEET") != key.npos)
        return Sheet;
    if (key.find("EXPORT") != key.npos)
        return ExportOut;
    if (key.find("LAYER") != key.npos)
        return Layers;
    if (key.starts_with("OPTION_"))
        return Sliders;
    if (key.starts_with("AUTO_"))
        return BatchStack;
    if (key.starts_with("FILE_"))
        return File;
    if (key.starts_with("VIEW_"))
        return Eye;
    return Wrench;
}
}  // namespace

void App::index_bar_commands() {
    if (command_ui.indexed)
        return;
    auto& menus = command_ui.menus;
    if (menus.empty())
        menus = menu_contents();
    auto& entries = command_ui.actions;
    const auto scan = [&](auto& self, const auto& list, const std::string& section, bool available) -> void {
        for (const auto& m : list) {
            if (!m.children.empty())
                self(self, m.children, m.title, available && m.enabled);
            else if (portable(m.action))
                entries.try_emplace(m.action, State::Choice{{BarKind::Action, m.action},
                                                            m.title,
                                                            section,
                                                            category(m.action),
                                                            available && m.enabled,
                                                            m.selected});
        }
    };
    scan(scan, menus, std::string{}, true);
    for (const auto& b : keys.menu) {
        if (!portable(b.name) || b.name == "POPUP/HOVER_PICKER" || entries.contains(b.name) ||
            (b.name.find('/') != std::string::npos && !b.name.starts_with("POPUP/")))
            continue;
        auto title = config::command_title(keys, b);
        if (title.empty() || title == b.name)
            continue;
        const bool active = b.scope.empty() || (b.scope == "compact" && panels.layout.liquid) ||
                            (b.scope == "timeline" && project.sheet()) || (b.scope == "motion" && motion) ||
                            (b.scope == "xsheet" && xview.open) || (b.scope == "paging" && paging_source) ||
                            (b.scope == "path" && (point_path || polygon_pending()));
        entries.try_emplace(
            b.name,
            State::Choice{
                {BarKind::Action, b.name}, std::move(title), config::command_section(b), category(b.name), active});
    }
    command_ui.indexed = true;
}
State::Choice App::describe_bar_item(const BarItem& item) const {
    if (item.kind == BarKind::Colors && item.active < item.colors.size())
        return {item, color_title(item.colors[item.active]), {}, 5};
    if (item.kind == BarKind::Divider)
        return {item, tr("bar.divider"), {}, 6};
    if (item.kind == BarKind::Action) {
        if (auto i = command_ui.actions.find(item.action); i != command_ui.actions.end())
            return i->second;
    } else if (item.kind == BarKind::Tool) {
        if (!item.subtool.empty()) {
            if (auto slot = keys.slot(item.subtool))
                return {item,
                        display_title(slot->title),
                        tool_name(slot->shelf()),
                        3,
                        slot->selectable(),
                        options.tool == slot->tool && keys.current(options.tool) == slot->id};
        } else if (auto t = toolbox_owner(item.action))
            return {item, toolbox_title(item.action), tool_name(*t), 3};
        else if (auto i = keys.custom_classes.find(item.action); i != keys.custom_classes.end())
            return {item, i->second, tr("key_manager.tools_2"), 3};
        else if (auto t = native_tool(item.action))
            return {item, tool_name(*t), tr("key_manager.tools_2"), 3, true, options.tool == *t};
    }
    return {item, tr("bar.unavailable"), {}, 0, false};
}
void App::bar_preview(ui::Painter& p, Box b, const BarItem& item, ui::Color ink, float size) {
    if (item.kind == BarKind::Divider) {
        if (b.w > b.h * 1.3f)
            p.line({b.x + b.w * .19f, b.y + b.h * .5f}, {b.x + b.w * .81f, b.y + b.h * .5f}, ink, 1.4f);
        else
            p.line({b.x + b.w * .5f, b.y + b.h * .19f}, {b.x + b.w * .5f, b.y + b.h * .81f}, ink, 1.4f);
        return;
    }
    if (item.kind == BarKind::Colors && item.active < item.colors.size()) {
        const bool group = item.colors.size() > 1;
        const float span = std::min({b.w - (group ? 11 : 4), b.h - 4, size + 2});
        if (span < 2)
            return;
        Box chip{b.x + (b.w - span) * .5f - (group ? 3 : 0), b.y + (b.h - span) * .5f, span, span};
        p.box(chip, ui::Color::rgb(item.colors[item.active]), 4, ui::palette(scene().theme()).edge, 1, true);
        if (group)
            glyph(p, {b.x + b.w - 12, b.y, 12, b.h}, Glyph::Down, ink, 10);
        return;
    }
    if (item.kind == BarKind::Tool) {
        auto engine = native_tool(item.action);
        if (auto* sub = item.subtool.empty() ? nullptr : keys.slot(item.subtool))
            engine = sub->target();
        else if (auto box = toolbox_owner(item.action))
            engine = box;
        auto key = item.subtool.empty() ? item.action : item.subtool;
        tool_mark(p, b, mark_for(keys, key), engine ? symbol(*engine) : Glyph::BrushSet, ink, size);
        return;
    }
    if (item.action.starts_with("FX/")) {
        for (auto& fx : fx::catalog())
            if (std::string_view(item.action).substr(3) == fx.key) {
                symbols::draw(p, {b.x + (b.w - size) / 2, b.y + (b.h - size) / 2, size, size}, fx.op, ink);
                return;
            }
    }
    auto icon = symbol_for(item.action);
    if (icon == Glyph::Play)
        playback_icon(p, b, ink, size);
    else
        glyph(p, b, icon, ink, size);
}
void App::bar_action(BarTarget bar, std::size_t index, const BarItem& item, Id id) {
    const auto& current = panels.layout.bars.get(bar);
    if (index >= current.size() || current[index] != item)
        return;
    if (item.kind == BarKind::Action) {
        if (auto i = command_ui.actions.find(item.action); i != command_ui.actions.end() && i->second.enabled) {
            if (item.action == "FILE_SAVE" &&
                (file_view.open || (project.sheet() && project.folder_project() && !project.editable())))
                save_all();
            else
                menu_action(item.action);
        }
    } else if (item.kind == BarKind::Tool) {
        if (!item.subtool.empty()) {
            if (auto* slot = keys.slot(item.subtool); slot && slot->selectable())
                choose_tool(slot->tool, slot->id);
        } else if (auto chosen = palette_choice(item.action))
            choose_tool(chosen->tool, chosen->slot);
        else if (auto family = native_tool(item.action))
            choose_tool(*family, {});
    } else if (item.kind == BarKind::Colors && item.active < item.colors.size()) {
        if (item.colors.size() == 1)
            set_color(item.colors.front());
        else {
            command_ui.group = State::Group{bar, index, id};
            rebuild = true;
        }
    }
}
void App::bar_changed(BarTarget target) {
    auto& ui = command_ui;
    if (ui.group && ui.group->target == target)
        ui.group.reset();
    panels.saved.inherited_bars.reset();
    panels.changed = rebuild = true;
}
void App::bar_add(BarTarget target, BarItem item) {
    auto& bars = panels.layout.bars;
    auto entries = bars.get(target);
    auto index = entries.size();
    if (auto& edit = command_ui.editor; edit && edit->bar == target) {
        if (edit->selected < entries.size())
            index = edit->selected + 1;
        edit->selected = index;
    }
    entries.insert(entries.begin() + index, std::move(item));
    bars.custom(target) = std::move(entries);
    bar_changed(target);
}

void App::bar_cell(State::Rail& rail, Id id, Id parent, Box rect, std::size_t i, std::size_t color) {
    const auto& item = panels.layout.bars.get(rail.target).at(i);
    auto value = color == none ? item : BarItem::ink(item.colors.at(color));
    const auto choice = describe_bar_item(value);
    const bool editing = command_ui.editor && command_ui.editor->bar == rail.target;
    const bool focused = editing ? command_ui.editor->selected == i : choice.selected;
    Widget cell{id, parent, Kind::Button, rect};
    cell.tip = cell.accessible_name =
        value.action == "STUDIO_SHORTCUTS" ? tr("layout.shortcuts_modifiers") : choice.title;
    cell.context_menu = true;
    cell.plain = true;
    cell.radius = ui::design::radius.pill(rect.w, rect.h);
    cell.selected = rail.group ? color == item.active : focused;
    const bool active = choice.enabled || editing;
    cell.enabled = active;
    cell.paint = [this, value, active, selected = cell.selected, group = rail.group, title = choice.title](auto& p,
                                                                                                           Box b) {
        auto c = ui::palette(scene().theme());
        auto ink = selected ? c.on_accent : c.ink;
        if (!active)
            ink.a *= ui::design::interaction.disabled_alpha;
        if (value.kind == BarKind::Divider)
            ink.a *= .58f;
        if (group) {
            p.text({b.x + 39, b.y, b.w - 43, b.h}, title, ink, ui::design::type.body.size);
            b.w = 36;
        }
        bar_preview(p, b, value, ink, std::min(19.f, b.h - 4));
    };
    cell.on_event = [this, bar = rail.target, choice, value, i, color](auto&, Id control, const auto& e) {
        bar_event(bar, {control, i, color}, value, control, e, choice.enabled);
    };
    // A disabled command still has a draggable slot. A separate contact
    // surface lets assistive clients report the correct disabled state.
    if (!active) {
        Widget handle{dynamic_id++, parent, Kind::Canvas, rect, 1};
        handle.context_menu = true;
        handle.on_event = cell.on_event;
        put(std::move(handle));
    }
    put(std::move(cell));
    auto real = widget_id(*this, id);
    if (value.action == "SCORE_MOTIONCHECK" || value.action == "STUDIO_PLAY_PAUSE")
        paper_loop.controls.push_back(real);
    rail.cells.push_back({real, i, color});
}
namespace {
std::size_t rail_slot(const State::Rail& rail) {
    return rail.fixed ? 3 : rail.preview ? 2 : rail.target == BarTarget::Selection ? 1 : 0;
}
Box strip_box(bool column, float along, float across, float length, float height) {
    return column ? Box{across, along, height, length} : Box{along, across, length, height};
}
void invalidate_drag(ui::Scene& s, const State::Drag& d) {
    // Cover the lifted glass, shadow and removal badge at both positions.
    s.invalidate_surface(d.surface, {d.at.x - 33, d.at.y - 63, 69, 98});
    if (d.destination)
        s.invalidate_surface(d.surface, d.destination->highlight.inset(-4));
}
Box drop_bounds(const State::Rail& rail, Box r) {
    if (!rail.limit)
        return r.inset(-4);
    // The two scroll buttons are also valid edge drop targets.
    if (rail.vertical)
        return {r.x - 4, r.y - 22, r.w + 8, r.h + 44};
    return {r.x - 22, r.y - 4, r.w + 44, r.h + 8};
}
bool inside_widget(const ui::Scene& s, Id id, Id host) {
    while (id && s.contains(id)) {
        if (id == host)
            return true;
        id = s.get(id).parent;
    }
    return false;
}
}  // namespace
void App::turn_command_bar(Id view) {
    auto& layout = panels.layout;
    if (!layout.panels.contains(view) || layout.panels.at(view).kind != Panel::Commands)
        return;
    if (auto stack = layout.dock.stack(view); stack && layout.dock.parent(layout.group(stack)))
        position_panel(view, layout.panels.at(view).vertical ? 3 : 1);
    else
        rotate_floating_panel(view);
}
Id App::bar_scroller(State::Rail& rail, Id parent, Box b, float total) {
    bool column = rail.vertical;
    const float length = column ? b.h : b.w, height = column ? b.w : b.h;
    const bool overflow = total > length + .01f;
    const float side = overflow ? std::clamp((length - rail.step) / 2, 0.f, chrome::commands.arrow) : 0.f;
    const float extent = length - side * 2;
    auto viewport = dynamic_id++;
    Widget viewport_box{
        viewport,
        parent,
        Kind::Group,
        {b.x + (column ? 0 : side), b.y + (column ? side : 0), column ? height : extent, column ? extent : height}};
    viewport_box.on_event = [this](auto&, Id id, const ui::Event& e) {
        if (!command_ui.drag || command_ui.drag->widget != id)
            return;
        const auto& d = *command_ui.drag;
        bar_event(d.bar, {id, d.index, d.color}, d.value, id, e);
    };
    put(std::move(viewport_box));
    rail.host = widget_id(*this, viewport);
    rail.surface = window_of(scene(), rail.host);
    rail.limit = std::max(0.f, total - extent);
    auto& offset = rail.view ? panels.layout.panels.at(rail.view).scroll : command_ui.offsets[rail_slot(rail)];
    rail.offset = offset = std::clamp(offset, 0.f, rail.limit);
    auto content = dynamic_id++;
    put({content, viewport, Kind::Group, strip_box(column, -offset, 0, std::max(total, extent), height)});
    rail.track = widget_id(*this, content);
    if (side >= 12) {
        for (int dir : {-1, 1}) {
            const Id arrow = dynamic_id++;
            Box slot = strip_box(column, dir < 0 ? 0 : length - side, 0, side, height);
            slot.x += b.x;
            slot.y += b.y;
            const auto glyph = column ? (dir < 0 ? Glyph::Up : Glyph::Down) : (dir < 0 ? Glyph::Back : Glyph::Forward);
            icon(
                arrow, parent, slot, glyph, tr(dir < 0 ? "bar.previous" : "bar.next"),
                [this, id = rail.host,
                 amount = dir * std::max(rail.step, std::min(rail.step * 3, extent - rail.step * .5f))] {
                    scroll_commands(id, amount);
                },
                false, dir < 0 ? offset > 0 : offset < rail.limit, 14);
            (dir < 0 ? rail.back : rail.forward) = widget_id(*this, arrow);
        }
    }
    return content;
}
void App::scroll_commands(Id host, float by) {
    auto it = std::ranges::find(command_ui.rails, host, &State::Rail::host);
    if (it == command_ui.rails.end() || !std::isfinite(by) || !it->limit || !scene().contains(it->track))
        return;
    auto& rail = *it;
    const auto next = std::clamp(rail.offset + by, 0.f, rail.limit);
    if (next == rail.offset)
        return;
    rail.offset = next;
    if (rail.view && panels.layout.panels.contains(rail.view)) {
        panels.layout.panels.at(rail.view).scroll = next;
        panels.changed = true;
    } else
        command_ui.offsets[rail_slot(rail)] = next;
    auto& s = scene();
    auto r = s.get(rail.track).bounds;
    (rail.vertical ? r.y : r.x) = -next;
    s.set_bounds(rail.track, r);
    if (rail.back)
        s.set_enabled(rail.back, next > 0);
    if (rail.forward)
        s.set_enabled(rail.forward, next < rail.limit);
    if (command_ui.group && inside_widget(s, command_ui.group->anchor, host)) {
        command_ui.group.reset();
        rebuild = true;
    }
}
void App::command_strip(BarTarget target, Id parent, Box b, bool preview) {
    const bool main = target == BarTarget::Main;
    const bool live = main && !preview;
    const Id view = live ? panels.building : 0;
    const bool column = view && panels.layout.panels.at(view).vertical;
    const float length = column ? b.h : b.w, breadth = column ? b.w : b.h;
    if (length < 42 || breadth < 15)
        return;
    index_bar_commands();
    const auto& entries = panels.layout.bars.get(target);
    const bool stock = live && !panels.layout.bars.main;
    constexpr auto rail_style = chrome::commands;
    const float h = std::min(rail_style.height, breadth);
    const float button_h = std::max(ui::design::type.body.size, h - 2 * rail_style.cap);
    const Id root = dynamic_id++;
    const float inset = (breadth - h) * .5f;
    Widget strip{root,
                 parent,
                 Kind::Group,
                 {b.x + (column ? inset : 0), b.y + (column ? 0 : inset), column ? h : length, column ? length : h}};
    strip.context_menu = true;
    strip.on_event = [this, target](auto&, Id id, const auto& e) {
        if (e.type == Input::Context)
            bar_context(target, none, id, e.position);
    };
    put(std::move(strip));
    State::Rail rail{target, 0, {}, preview, false};
    rail.view = view;
    rail.vertical = column;
    const float end = preview ? length : std::max(0.f, length - rail_style.editor);
    const auto gaps = std::ranges::count(entries, BarKind::Divider, &BarItem::kind);
    const auto count = entries.size() - gaps;
    const float step = std::clamp((end - rail_style.length(0, gaps, 0)) / std::max<std::size_t>(1, count),
                                  rail_style.step_min, rail_style.step_max);
    const float total = rail_style.length(count, gaps, step);
    rail.step = step;
    if (preview && command_ui.editor && command_ui.editor->selected < entries.size()) {
        auto pos = command_ui.editor->selected;
        float at = rail_style.padding;
        for (std::size_t i = 0; i < pos; ++i)
            at += entries[i].kind == BarKind::Divider ? rail_style.divider : step;
        auto& offset = command_ui.offsets[2];
        const float arrows = total > end ? std::clamp(end - step, 0.f, 2 * rail_style.arrow) : 0;
        if (at < offset)
            offset = at - rail_style.padding;
        else if (at + step > end - arrows + offset)
            offset = at + step + rail_style.padding - end + arrows;
    }
    const auto track = bar_scroller(rail, root, strip_box(column, 0, 0, end, h), total);
    static constexpr Id ids[]{107, 102, 103, 104, 116, 20305, 0, 105, 106, 15727, 0, 108, 117, 109, LiquidEnter, 118};
    float x = rail_style.padding;
    for (std::size_t i = 0; i < entries.size();) {
        if (entries[i].kind == BarKind::Divider) {
            bar_cell(rail, dynamic_id++, track, strip_box(column, x, rail_style.cap, rail_style.divider, button_h),
                     i++);
            x += rail_style.divider;
            continue;
        }
        auto next = i + 1;
        while (next < entries.size() && entries[next].kind != BarKind::Divider)
            ++next;
        const float span = (next - i) * step;
        auto group = track;
        float left = x;
        if (live) {
            group = dynamic_id++;
            Widget capsule{group, track, Kind::Panel,
                           strip_box(column, x - rail_style.cap, 0, span + 2 * rail_style.cap, h)};
            capsule.radius = h / 2;
            capsule.translucent = preferences_.placement == GlassPlacement::Panels;
            capsule.glass_on_background = !panels.floating && !panels.layout.liquid && !popup_view;
            put(std::move(capsule));
            left = rail_style.cap;
        }
        for (; i < next; ++i) {
            const auto cell = stock ? ids[i] : dynamic_id++;
            bar_cell(rail, cell, group, strip_box(column, left, rail_style.cap, step, button_h), i);
            left += step;
            x += step;
        }
    }
    if (entries.empty())
        label(dynamic_id++, track, strip_box(column, 4, 1, std::max(1.f, end - 8), h - 2),
              column ? "+" : tr("bar.drop"), 12, ui::Align::Center);
    if (!preview) {
        Id gear = live ? 41120 : 41121;
        icon(
            gear, root, strip_box(column, end, 2, chrome::controls.tool, h - 4), Glyph::Sliders,
            tr(main ? "bar.edit" : "bar.editSelection"), [this, target] { open_command_bar(target); },
            command_ui.editor && command_ui.editor->bar == target, true, 16);
    }
    command_ui.rails.push_back(std::move(rail));
}

std::optional<State::Spot> App::bar_spot(const State::Drag& d) {
    auto& s = scene();
    for (auto it = command_ui.rails.rbegin(); it != command_ui.rails.rend(); ++it) {
        const auto& rail = *it;
        if (rail.fixed || rail.surface != d.surface || !s.contains(rail.host) || !s.get(rail.host).visible)
            continue;
        auto r = s.bounds(rail.host);
        if (!drop_bounds(rail, r).contains(d.at))
            continue;
        if (rail.group && d.value.kind != BarKind::Colors)
            continue;
        const auto& items = panels.layout.bars.get(rail.target);
        State::Spot spot{rail.target};
        if (rail.group) {
            if (rail.cells.empty())
                continue;
            spot.group = true;
            spot.index = rail.cells.front().index;
            for (auto& entry : rail.cells) {
                auto box = s.bounds(entry.widget);
                bool after = d.at.y >= box.y + box.h / 2;
                spot.color = entry.color + std::size_t(after);
                spot.highlight = {r.x + 5, box.y + (after ? box.h : 0) - 1.5f, r.w - 10, 3};
                if (!after)
                    break;
            }
            return spot;
        }
        spot.index = 0;
        const bool column = rail.vertical;
        float x = (column ? r.y : r.x) + 3;
        const float at = column ? std::clamp(d.at.y, r.y, r.y + r.h) : std::clamp(d.at.x, r.x, r.x + r.w);
        for (auto& entry : rail.cells) {
            auto box = s.bounds(entry.widget);
            const float start = column ? box.y : box.x, length = column ? box.h : box.w;
            if (d.value.kind == BarKind::Colors && entry.index < items.size() &&
                items[entry.index].kind == BarKind::Colors && std::abs(at - (start + length / 2)) < length * .26f) {
                spot.index = entry.index;
                spot.group = true;
                spot.highlight = box;
                return spot;
            }
            bool after = at >= start + length * .5f;
            spot.index = entry.index + std::size_t(after);
            x = start + (after ? length : 0);
            if (!after)
                break;
        }
        spot.highlight = column ? Box{r.x + 3, x - 1.5f, r.w - 6, 3} : Box{x - 1.5f, r.y + 3, 3, r.h - 6};
        return spot;
    }
    return {};
}
void App::bar_drop(const State::Drag& d) {
    if (d.cancelled || !d.moved || !d.armed)
        return;
    auto dest = d.destination;
    const bool copy = d.index == none;
    if (!dest && copy)
        return;
    auto& bars = panels.layout.bars;
    auto src = bars.get(d.bar);
    const auto target = dest ? dest->target : d.bar;
    bool active_in_group = false;
    if (!copy) {
        if (d.index >= src.size())
            return;
        auto& origin = src[d.index];
        const bool part = d.color != none;
        if (part && (origin.kind != BarKind::Colors || d.color >= origin.colors.size() ||
                     BarItem::ink(origin.colors[d.color]) != d.value))
            return;
        if (!part && origin != d.value)
            return;
        const bool same = dest && target == d.bar;
        if (same && dest->group && dest->index == d.index && (!part || dest->color == none))
            return;
        if (part && origin.colors.size() > 1) {
            active_in_group = origin.active == d.color && same && dest->group && dest->index == d.index;
            origin.colors.erase(origin.colors.begin() + d.color);
            if (origin.active > d.color)
                --origin.active;
            if (origin.active >= origin.colors.size())
                origin.active = origin.colors.size() - 1;
            if (same && dest->group && dest->index == d.index && dest->color > d.color)
                --dest->color;
        } else {
            src.erase(src.begin() + d.index);
            if (same && dest->index > d.index)
                --dest->index;
        }
    }
    auto result = target == d.bar ? src : bars.get(target);
    if (dest) {
        if (dest->group) {
            if (dest->index >= result.size() || result[dest->index].kind != BarKind::Colors ||
                d.value.kind != BarKind::Colors)
                return;
            auto& group = result[dest->index];
            auto at = std::min(dest->color, group.colors.size());
            if (active_in_group)
                group.active = at;
            else if (at <= group.active)
                group.active += d.value.colors.size();
            group.colors.insert(group.colors.begin() + at, d.value.colors.begin(), d.value.colors.end());
        } else {
            if (dest->index > result.size())
                return;
            result.insert(result.begin() + dest->index, d.value);
        }
    }
    if (!copy && target != d.bar) {
        bars.custom(d.bar) = std::move(src);
        bar_changed(d.bar);
    }
    if (bars.get(target) != result) {
        bars.custom(target) = std::move(result);
        bar_changed(target);
    }
    if (auto& editor = command_ui.editor; editor)
        editor->selected = dest && editor->bar == target ? dest->index : none;
}

void App::bar_context(BarTarget bar, std::size_t index, Id id, ui::Point point, std::size_t color) {
    auto& items = panels.layout.bars.get(bar);
    const bool valid = index < items.size();
    const bool ink = valid && items[index].kind == BarKind::Colors;
    std::vector<ui::MenuItem> rows;
    rows.push_back({tr(bar == BarTarget::Main ? "bar.edit" : "bar.editSelection"), "custom"});
    Id view = 0;
    for (auto& rail : command_ui.rails)
        if (rail.view && (inside_widget(scene(), id, rail.host) || scene().get(rail.host).parent == id)) {
            view = rail.view;
            rows.push_back({tr(rail.vertical ? "panel_menu.horizontal" : "panel_menu.vertical"), "turn"});
            break;
        }
    rows.emplace_back();
    rows.push_back({tr("bar.addColor"), "color"});
    if (ink) {
        rows.push_back({tr("bar.join"), "group"});
        rows.push_back({tr("bar.color"), "change"});
    }
    rows.push_back({tr("bar.divider"), "divider"});
    rows.push_back({tr("bar.remove"), "delete", {}, valid});
    scene().context_menu(id, point, std::move(rows), [this, bar, index, color, view](std::string_view action) {
        if (action == "turn") {
            turn_command_bar(view);
            return;
        }
        auto& bars = panels.layout.bars;
        auto items = bars.get(bar);
        auto at = index < items.size() ? index + 1 : items.size();
        if (action == "custom") {
            open_command_bar(bar);
            if (command_ui.editor)
                command_ui.editor->selected = index;
            return;
        }
        if (action == "color" || action == "divider") {
            items.insert(items.begin() + at,
                         action == "divider" ? BarItem::divider() : BarItem::ink(ink_colors[ink_index]));
        } else if (index < items.size()) {
            auto& item = items[index];
            if (action == "delete") {
                if (color < item.colors.size() && item.colors.size() > 1) {
                    item.colors.erase(item.colors.begin() + color);
                    if (item.active > color || item.active == item.colors.size())
                        --item.active;
                } else
                    items.erase(items.begin() + index);
            } else if (action == "group" && item.kind == BarKind::Colors) {
                item.colors.push_back(ink_colors[ink_index]);
            } else if (action == "change" && item.kind == BarKind::Colors) {
                auto pos = color < item.colors.size() ? color : item.active;
                choose_color(item.colors[pos], true, [this, bar, index, item, pos](unsigned rgb) {
                    auto& bars = panels.layout.bars;
                    auto list = bars.get(bar);
                    if (index < list.size() && list[index] == item) {
                        list[index].colors[pos] = rgb;
                        bars.custom(bar) = std::move(list);
                        bar_changed(bar);
                    }
                });
                return;
            } else
                return;
        } else
            return;
        bars.custom(bar) = std::move(items);
        if (command_ui.editor && command_ui.editor->bar == bar)
            command_ui.editor->selected = none;
        bar_changed(bar);
    });
}
void App::bar_event(BarTarget bar, State::Cell cell, BarItem value, Id id, const ui::Event& e, bool enabled) {
    auto& state = command_ui;
    auto& drag = state.drag;
    const bool palette = cell.index == none;
    if (e.type == Input::Context && !palette) {
        bar_context(bar, cell.index, id, e.position, cell.color);
        return;
    }
    if (e.type == Input::Down) {
        state.suppress = 0;
        drag = State::Drag{.widget = id,
                           .surface = e.surface,
                           .bar = bar,
                           .index = cell.index,
                           .color = cell.color,
                           .value = std::move(value),
                           .down = e.position,
                           .at = e.position,
                           .press = Clock::now(),
                           .mobile = e.device == ui::Device::Touch};
        auto& d = *drag;
#ifdef RETAS_MOBILE
        d.mobile |= e.device == ui::Device::Pen || e.device == ui::Device::Eraser;
#endif
#ifdef __APPLE__
        constexpr auto modifier = ui::Command;
#else
        constexpr auto modifier = ui::Control;
#endif
        d.armed = palette || ((e.modifiers | liquid.modifiers.held) & modifier);
        if (d.armed) {
            d.lifted = d.press;
            // A finger may still scroll the catalogue vertically. Bar
            // reordering takes exclusive capture only after the hold.
            if (!palette || e.device != ui::Device::Touch)
                scene().claim_drag();
        } else if (d.mobile)
            scene().cancel_context_press();
        return;
    }
    if (e.type == Input::Cancel) {
        if (drag && drag->widget == id) {
            if (drag->armed)
                invalidate_drag(scene(), *drag);
            drag.reset();
        }
        state.suppress = 0;
        return;
    }
    if ((e.type == Input::Move || e.type == Input::Up) && drag && drag->widget == id) {
        auto& d = *drag;
        auto distance = std::hypot(e.position.x - d.down.x, e.position.y - d.down.y);
        if (distance > ui::drag_threshold(e.device)) {
            if (!d.armed)
                d.cancelled = true;
            if (!d.moved && d.armed && e.type == Input::Move) {
                // Follow the fixed viewport when the source button can
                // disappear behind a scrolling edge during this drag.
                for (auto& rail : state.rails)
                    if (rail.limit && inside_widget(scene(), id, rail.host) && scene().transfer_drag(rail.host)) {
                        d.widget = rail.host;
                        break;
                    }
            }
            d.moved = true;
        }
        if (d.armed && !d.cancelled)
            invalidate_drag(scene(), d);
        d.at = e.position;
        if (d.moved && d.armed && !d.cancelled) {
            d.destination = bar_spot(d);
            invalidate_drag(scene(), d);
        }
        if (e.type == Input::Up) {
            if (d.moved || d.cancelled || (d.mobile && d.armed && !palette)) {
                state.suppress = id;
                bar_drop(d);
            }
            if (d.armed)
                invalidate_drag(scene(), d);
            drag.reset();
        }
        return;
    }
    if (e.type != Input::Action)
        return;
    if (std::exchange(state.suppress, 0) == id && e.device != ui::Device::Keyboard)
        return;
    if (palette) {
        bar_add(bar, std::move(value));
        return;
    }
    if (cell.color != none) {
        auto& bars = panels.layout.bars;
        auto items = bars.get(bar);
        if (cell.index >= items.size() || cell.color >= items[cell.index].colors.size())
            return;
        auto& group = items[cell.index];
        group.active = cell.color;
        const auto color = group.colors[cell.color];
        bars.custom(bar) = std::move(items);
        bar_changed(bar);
        set_color(color);
        return;
    }
    if (state.editor && state.editor->bar == bar) {
        state.editor->selected = cell.index;
        if (value.kind == BarKind::Colors && value.colors.size() > 1)
            state.group = State::Group{bar, cell.index, id};
        rebuild = true;
    } else if (enabled)
        bar_action(bar, cell.index, value, id);
}
void App::update_bar_controls(Clock::time_point now) {
    auto& state = command_ui;
    if (state.launcher.root && !state.launcher.dragging && !state.group && !state.drag)
        position_selection_commands();
    if (!state.drag)
        return;
    auto& d = *state.drag;
    if (scene().captured() != d.widget) {
        state.drag.reset();
        return;
    }
    if (d.mobile && d.index == none && !d.moved && now - d.press >= chrome::commands.arm_palette)
        scene().claim_drag();
    if (d.mobile && !d.armed && !d.cancelled && now - d.press >= chrome::commands.arm_reorder) {
        d.lifted = now;
        d.armed = true;
        scene().claim_drag();
    }
    if (!d.armed || d.cancelled || (!d.moved && (d.index == none || !d.mobile)))
        return;
    if (d.moved) {
        const float dt = std::clamp(std::chrono::duration<float>(now - d.scrolled).count(), 0.f, .05f);
        d.scrolled = now;
        for (auto& rail : state.rails) {
            if (!rail.limit || rail.fixed || rail.surface != d.surface)
                continue;
            auto r = scene().bounds(rail.host);
            if (!drop_bounds(rail, r).contains(d.at))
                continue;
            auto pos = rail.vertical ? d.at.y - r.y : d.at.x - r.x;
            const auto extent = rail.vertical ? r.h : r.w;
            const auto zone = std::min(chrome::commands.edge_scroll, extent * .5f);
            const auto dir = std::min(pos - zone, 0.f) + std::max(pos + zone - extent, 0.f);
            if (dir) {
                invalidate_drag(scene(), d);
                scroll_commands(rail.host, dt * dir * 15.f);
                if (!state.drag)
                    return;
                d.destination = bar_spot(d);
                invalidate_drag(scene(), d);
            }
            break;
        }
    }
    const bool started = !d.lift.target();
    d.lift.target(1);
    const auto elapsed = std::chrono::duration<float>(std::max(now, d.lifted) - d.lifted).count();
    d.lifted = std::max(now, d.lifted);
    if (d.lift.advance(elapsed, preferences_.liquid.reduce_motion) || started)
        invalidate_drag(scene(), d);
}
void App::bar_ghost(ui::Painter& p, Id surface) {
    const auto& drag = command_ui.drag;
    if (!drag || drag->surface != surface || !drag->armed || drag->cancelled ||
        (!drag->moved && (drag->index == none || !drag->mobile)))
        return;
    const auto& d = *drag;
    auto c = ui::palette(scene().theme());
    if (d.destination) {
        auto mark = d.destination->highlight;
        if (d.destination->group && d.destination->color == none) {
            auto tint = c.accent;
            tint.a = .26f;
            p.control(mark, tint, 9, true, c.accent, 1.5f);
        } else
            p.box(mark, c.accent, 1.5f);
    }
    const float lift = d.lift.value(), side = 31 + 11 * lift;
    Box b{d.at.x - side / 2, d.at.y - side / 2 - (d.mobile ? 32.f : 13.f) * lift, side, side};
    const auto roles = ui::design::colors(scene().theme());
    auto shadow = roles.overlay;
    auto shade = b.inset(-shadow.spread);
    shade.y += shadow.y * lift;
    shadow.color.a *= lift;
    p.box(shade, shadow.color, ui::design::radius.dialog);
    p.capsule(b, c.elevated);
    bar_preview(p, b, d.value, c.ink, 18 + 6 * lift);
    if (!d.destination && d.moved && d.index != none) {
        Box badge{b.x + b.w - 12, b.y - 4, 18, 18};
        p.box(badge, roles.danger, 9);
        glyph(p, badge, Glyph::Close, ui::design::readable_ink(roles.danger, c.on_accent),
              ui::design::type.caption.size);
    }
}
bool App::dismiss_command_ui() {
    if (command_ui.drag) {
        command_ui.pan.reset();
        command_ui.drag.reset();
        scene().cancel_capture();
    } else if (command_ui.group)
        command_ui.group.reset();
    else if (command_ui.editor) {
        command_ui.editor.reset();
        command_ui.choices.clear();
    } else
        return false;
    rebuild = true;
    return true;
}
bool App::command_input(const ui::Event& event) {
    auto& pan = command_ui.pan;
    if (event.type == Input::WindowBlur) {
        pan.reset();
        if (command_ui.group || command_ui.drag)
            rebuild = true;
        command_ui.group.reset();
        command_ui.drag.reset();
        return false;
    }
    if (scene().popup() || scene().modal()) {
        pan.reset();
        return false;
    }
    if (pan && event.pointer == pan->pointer && event.surface == pan->surface &&
        (event.type == Input::Move || event.type == Input::Up || event.type == Input::Cancel)) {
        if (command_ui.drag && command_ui.drag->armed)
            pan.reset();
        else {
            auto dist = [&](ui::Point from) {
                return pan->column ? event.position.y - from.y : event.position.x - from.x;
            };
            if (event.type == Input::Move && !pan->moving &&
                std::abs(dist(pan->down)) > ui::drag_threshold(event.device)) {
                pan->moving = true;
                scene().cancel_capture();
            }
            const bool moved = pan->moving;
            if (moved && event.type != Input::Cancel) {
                scroll_commands(pan->host, -dist(pan->last));
                pan->last = event.position;
            }
            if (event.type != Input::Move)
                pan.reset();
            if (moved)
                return true;
        }
    }
    if (!scene().captured() && !command_ui.group &&
        (event.type == Input::Down || event.type == Input::Wheel || event.type == Input::Pan)) {
        auto hit = scene().hit(event.position, event.surface);
        if (event.type == Input::Down)
            pan.reset();
        for (auto& rail : command_ui.rails) {
            if (!rail.limit || rail.surface != event.surface ||
                (hit ? !inside_widget(scene(), hit, rail.host) : !scene().bounds(rail.host).contains(event.position)))
                continue;
            if (event.type == Input::Down) {
                if (event.button != 3)
                    pan = State::Pan{rail.host,      event.surface,  event.pointer,
                                     event.position, event.position, rail.vertical};
                break;
            }
            const bool wheel = event.type == Input::Wheel;
            auto dx = event.wheel.x * (wheel ? 1.f : -1.f), dy = -event.wheel.y;
            const float by = std::abs(dx) > std::abs(dy) ? dx : dy;
            scroll_commands(rail.host, by * (wheel ? rail.step : 1.f));
            return true;
        }
    }
    if (event.type != Input::Down || !command_ui.group || scene().captured())
        return false;
    auto id = command_ui.group_root;
    if (id && scene().contains(id) && window_of(scene(), id) == event.surface &&
        scene().bounds(id).contains(event.position))
        return false;
    command_ui.group.reset();
    rebuild = true;
    return true;
}
void App::bar_group(Box safe) {
    auto& menu = *command_ui.group;
    const auto& all = panels.layout.bars.get(menu.target);
    auto& s = scene();
    if (menu.index >= all.size() || all[menu.index].colors.empty() || !s.contains(menu.anchor)) {
        command_ui.group.reset();
        return;
    }
    auto surface = window_of(s, menu.anchor);
    if (surface)
        safe = s.viewport(surface);
    const auto& item = all[menu.index];
    const auto anchor = s.bounds(menu.anchor);
    const float w = std::min(213.f, safe.w - 8), h = std::min(8.f + 36.f * item.colors.size(), safe.h - 8);
    if (w < 50 || h < 20) {
        command_ui.group.reset();
        return;
    }
    float x = std::clamp(anchor.x + anchor.w * .5f - w * .5f, safe.x + 4, safe.x + safe.w - w - 4);
    auto y = anchor.y + anchor.h + 5;
    if (y + h > safe.y + safe.h - 4)
        y = anchor.y - h - 5;
    y = std::clamp(y, safe.y + 4, safe.y + safe.h - h - 4);
    Widget panel{41140, 0, Kind::Panel, {x, y, w, h}, 42};
    panel.surface = surface;
    panel.translucent = preferences_.placement != GlassPlacement::Off;
    panel.radius = 13;
    put(std::move(panel));
    command_ui.group_root = 41140;
    put({41141, 41140, Kind::Group, {4, 4, w - 8, h - 8}});
    State::Rail rail{menu.target, 41141, {}, false, true, surface};
    for (std::size_t i = 0; i < item.colors.size(); ++i)
        bar_cell(rail, dynamic_id++, 41141, {1, 1 + 36.f * i, w - 19, 34}, menu.index, i);
    s.set_vertical_scroll(41141, 36.f * item.colors.size(), menu.scroll, 36);
    command_ui.rails.push_back(std::move(rail));
}

void App::selection_commands(Box safe) {
    auto& launcher = command_ui.launcher;
    if (!panels.layout.bars.show_selection || !scene().contains(Canvas) || !project.active_id() ||
        !project.editable() || file_view.open || motion || playing || free_transform || canvas_size || xview.open ||
        in_light_page() || paper.empty() || alignment || opening.valid())
        return;
    auto& doc = *project.active().document;
    if (!doc.region_selection.active() || doc.has_floating_selection() || doc.has_floating_transform() ||
        doc.has_text_preview() || doc.has_frame_move() || doc.has_vanishing_point_move())
        return;
    const auto revision = doc.region_selection_generation();
    auto owner = project.active_id();
    if (launcher.owner != owner || launcher.revision != revision) {
        launcher = {};
        launcher.owner = owner;
        launcher.revision = revision;
    }
    const Id surface = window_of(scene(), Canvas);
    auto canvas = scene().bounds(Canvas).clipped(surface ? scene().viewport(surface) : safe).inset(5);
    if (canvas.w < 128 || canvas.h < 60)
        return;
    // Two outer margins, the settings button and the strip's two caps.
    float width = 4 + chrome::commands.editor + 2 * chrome::commands.padding;
    for (const auto& entry : panels.layout.bars.get(BarTarget::Selection))
        width += entry.kind == BarKind::Divider ? chrome::commands.divider : chrome::commands.step_max;
    width = std::clamp(width, 124.f, canvas.w);
    launcher.root = 41135;
    Widget host{launcher.root, 0, Kind::Group, {canvas.x, canvas.y, width, 53}, 10};
    host.surface = surface;
    host.hit_test = [](auto, auto) { return false; };
    put(std::move(host));
    Widget bar{41136, launcher.root, Kind::Panel, {0, 0, width, 39}};
    bar.radius = 19.5f;
    bar.translucent = preferences_.placement != GlassPlacement::Off;
    put(std::move(bar));
    command_strip(BarTarget::Selection, 41136, {2, 0, width - 4, 39});
    Widget grip{41137, launcher.root, Kind::Canvas, {(width - 72) / 2, 39, 72, 14}};
    grip.tip = grip.accessible_name = tr("bar.move");
    grip.paint = [this](auto& p, Box r) {
        p.capsule({r.x + 9, r.y + 4, r.w - 18, 5}, ui::palette(scene().theme()).secondary);
    };
    grip.on_event = [this](auto& s, Id, const auto& e) {
        auto& bar = command_ui.launcher;
        if (e.type == Input::Down) {
            bar.down = e.position;
            bar.start = bar.offset;
            bar.dragging = true;
            s.claim_drag();
        } else if (e.type == Input::Cancel) {
            bar.dragging = false;
            bar.offset = bar.start;
            position_selection_commands();
        } else if (bar.dragging && (e.type == Input::Move || e.type == Input::Up)) {
            bar.offset = {bar.start.x + e.position.x - bar.down.x, bar.start.y + e.position.y - bar.down.y};
            if (e.type == Input::Up)
                bar.dragging = false;
            position_selection_commands();
        }
    };
    put(std::move(grip));
    position_selection_commands();
}
void App::position_selection_commands() {
    auto& state = command_ui.launcher;
    auto& s = scene();
    if (!state.root || !s.contains(state.root) || !s.contains(Canvas))
        return;
    auto hide = [&] { s.set_visible(state.root, false); };
    if (!project.active_id() || project.active_id() != state.owner || !project.editable() || paper.empty() || motion ||
        playing || free_transform || gesture || helper_drag || dragging)
        return hide();
    auto& sel = project.active().document->region_selection;
    if (!sel.active())
        return hide();
    auto box = sel.document_bounds();
    if (box.width <= 0 || box.height <= 0)
        return hide();
    const auto map = transform_view();
    const auto shape = map.map({double(box.x), double(box.y)});
    double x0 = shape.x, x1 = shape.x, y0 = shape.y, y1 = shape.y;
    for (int i = 1; i <= 3; ++i) {
        auto q = map.map({double(box.x) + ((i & 1) ? box.width : 0), double(box.y) + ((i & 2) ? box.height : 0)});
        x0 = std::min(x0, q.x);
        x1 = std::max(x1, q.x);
        y0 = std::min(y0, q.y);
        y1 = std::max(y1, q.y);
    }
    const auto surface = s.get(state.root).surface;
    auto view = s.bounds(Canvas).clipped(surface ? s.viewport(surface) : command_ui.safe).inset(5);
    auto r = s.get(state.root).bounds;
    if (!std::isfinite(x0 + x1 + y0 + y1) || view.w < r.w || view.h < r.h || x1 < view.x || x0 > view.x + view.w ||
        y1 < view.y || y0 > view.y + view.h)
        return hide();
    const float bottom = view.y + view.h - r.h;
    float y = float(y1) + 9;
    if (y > bottom && (y0 - r.h - 9 >= view.y || y0 - view.y > view.y + view.h - y1))
        y = float(y0) - r.h - 9;
    r.x = std::clamp(float((x0 + x1) * .5) - r.w * .5f + state.offset.x, view.x, view.x + view.w - r.w);
    r.y = std::clamp(y + state.offset.y, view.y, bottom);
    s.set_bounds(state.root, r);
    s.set_visible(state.root, true);
}
void App::command_overlay(Box safe) {
    command_ui.safe = safe;
    selection_commands(safe);
    if (command_ui.editor)
        command_palette(safe);
    if (command_ui.group)
        bar_group(safe);
    std::set<Id> surfaces;
    for (auto& rail : command_ui.rails)
        surfaces.insert(rail.surface);
    for (auto surface : surfaces) {
        // A plain group paints the drag preview without claiming wheel
        // events from scrollable panels anywhere on the same surface.
        Widget layer{dynamic_id++, 0, Kind::Group, scene().viewport(surface), 45};
        layer.surface = surface;
        layer.paint = [this, surface](auto& p, Box) { bar_ghost(p, surface); };
        put(std::move(layer));
    }
}
}  // namespace retas::studio
