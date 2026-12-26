#include "app.hpp"
#include "tool_palette.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio {
void App::open_command_bar(BarTarget target) {
    if (scene().modal() || gesture || helper_drag || home.visible)
        return;
    if (scene().popup())
        scene().dismiss();
    command_ui.group.reset();
    command_ui.drag.reset();
    command_ui.editor = BarInteraction::Editor{.bar = target};
    command_editor_items();
    rebuild = true;
}

namespace {
using ui::Id;
using ui::Widget;
using ui::Kind;
using ui::Input;
using Box = ui::Rect;
using State = BarInteraction;
constexpr auto none = State::none;
constexpr Id panel = 41122, list = 41124, search = 41125;
// The palette can mix CJK names, file extensions and Latin tool names.
// Split on code point boundaries, preferring a space before a format name.
struct Caption {
    std::string first, second;
    float size{11};
};
Caption tile_caption(std::string_view text, float width) {
    auto advance = [](unsigned char c) {
        if ((c & 0xc0) == 0x80)
            return 0.f;
        if (c >= 0x80)
            return 1.f;
        if (c == ' ' || c == 'i' || c == 'l' || c == '.')
            return .34f;
        if (c == 'm' || c == 'w' || (c >= 'A' && c <= 'Z'))
            return .8f;
        return .61f;
    };
    float total = 0;
    for (auto c : text)
        total += advance(c);
    if (total * 11 <= width)
        return {std::string(text)};
    std::size_t split = 0;
    float left = 0, score = total + 4, longest = total;
    for (std::size_t i = 1; i < text.size(); ++i) {
        left += advance(text[i - 1]);
        const auto next = static_cast<unsigned char>(text[i]);
        if (!advance(next) || text[i] == ' ' || text[i] == '.' || text.substr(i).starts_with("…"))
            continue;
        const bool space = text[i - 1] == ' ';
        const bool word = next < 128 && static_cast<unsigned char>(text[i - 1]) < 128;
        const auto span = std::max(left, total - left);
        float cost = span + (space ? 0.f : word ? 3.f : .75f);
        if (cost < score) {
            score = cost;
            split = i;
            longest = span;
        }
    }
    const auto size = std::clamp(width / std::max(1.f, longest), 10.f, 11.f);
    auto part = [&](std::string_view label) {
        while (!label.empty() && label.back() == ' ')
            label.remove_suffix(1);
        float length = 0;
        for (auto c : label)
            length += advance(c);
        if (length * size <= width)
            return std::string(label);
        std::size_t i = 0;
        float used = 1;
        while (i < label.size() && (used + advance(label[i])) * size <= width)
            used += advance(label[i++]);
        return std::string(label.substr(0, i)) + "…";
    };
    if (!split)
        return {part(text), {}, size};
    return {part(text.substr(0, split)), part(text.substr(split)), size};
}
bool match(std::string_view value, std::string_view query) {
    auto fold = [](unsigned char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : int(c); };
    return query.empty() || std::search(value.begin(), value.end(), query.begin(), query.end(),
                                        [&](char a, char b) { return fold(a) == fold(b); }) != value.end();
}
}  // namespace
void App::command_editor_items() {
    index_bar_commands();
    auto& out = command_ui.choices;
    out.clear();
    std::set<std::string> seen;
    auto add = [&](const auto& key) {
        if (auto i = command_ui.actions.find(key); i != command_ui.actions.end() && seen.insert(key).second)
            out.push_back(i->second);
    };
    auto menu = [&](auto& self, const auto& entries) -> void {
        for (const auto& m : entries) {
            add(m.action);
            if (!m.children.empty())
                self(self, m.children);
        }
    };
    // Desktop sends its native menu tree to the host by move. Rebuild
    // the list on opening the editor to preserve the visible menu order.
    if (command_ui.menus.empty())
        menu(menu, menu_contents());
    else
        menu(menu, command_ui.menus);
    for (auto& b : keys.menu)
        add(b.name);
    for (auto& [key, _] : command_ui.actions)
        add(key);
    std::set<std::string> tools;
    auto tool = [&](std::string key) {
        if (tools.insert(key).second)
            out.push_back(describe_bar_item({BarKind::Tool, std::move(key)}));
    };
    for (auto& b : keys.tools)
        if (b.subtool.empty() && (native_tool(b.name) || palette_binding(b.name)))
            tool(b.name);
    for (auto& [id, title] : keys.custom_classes)
        tool(id);
    for (auto& slot : keys.subtools) {
        tool(toolbox_id(slot.shelf(), slot.shelf_group));
        out.push_back(describe_bar_item({BarKind::Tool, tool_code(slot.tool), slot.id}));
    }
    std::set<unsigned> seen_color;
    auto add_color = [&](unsigned rgb, const char* section) {
        if (!seen_color.insert(rgb).second)
            return;
        auto item = describe_bar_item(BarItem::ink(rgb));
        item.section = tr(section);
        out.push_back(std::move(item));
    };
    for (auto c : ink_colors)
        add_color(c, "fillArea.ink");
    for (auto c : drawing_colors)
        add_color(c, "workspace.palette");
    for (auto c : preferences_.liquid.favorites)
        add_color(c, "workspace.palette");
    for (auto c : recent_colors)
        add_color(c, "workspace.color_history");
}
void App::command_palette(Box safe) {
    auto& state = command_ui;
    auto& editor = *state.editor;
    const auto target = editor.bar;
    const auto& items = panels.layout.bars.get(target);
    const bool selected = editor.selected < items.size();
    const float w = std::min(578.f, safe.w - 12), h = std::min(501.f, safe.h - 12);
    if (w < 180 || h < 226)
        return;
    auto start = editor.origin.value_or(ui::Point{safe.x + (safe.w - w) / 2, safe.y + (safe.h - h) * .58f});
    auto clamp = [safe, w, h](ui::Point p) {
        return ui::Point{std::clamp(p.x, safe.x + 4, safe.x + safe.w - w - 4),
                         std::clamp(p.y, safe.y + 4, safe.y + safe.h - h - 4)};
    };
    start = clamp(start);
    Widget popup{panel, 0, Kind::Panel, {start.x, start.y, w, h}, 32};
    popup.translucent = preferences_.placement != GlassPlacement::Off;
    popup.radius = 19;
    put(std::move(popup));
    Widget header{41123, panel, Kind::Canvas, {9, 6, w - 55, 33}};
    header.accessible_name = tr(target == BarTarget::Main ? "bar.edit" : "bar.editSelection");
    header.paint = [this, name = header.accessible_name](auto& p, Box b) {
        auto c = ui::palette(scene().theme());
        glyph(p, {b.x, b.y, 22, b.h}, Glyph::Drag, c.secondary, 16);
        p.text({b.x + 25, b.y, b.w - 25, b.h}, name, c.ink, 16);
    };
    header.on_event = [this, clamp](auto& s, Id, const auto& ev) {
        if (!command_ui.editor)
            return;
        auto& e = *command_ui.editor;
        if (ev.type == Input::Down) {
            auto r = s.bounds(panel);
            e.grab = {ev.position.x - r.x, ev.position.y - r.y};
            e.dragging = true;
            s.claim_drag();
        } else if (ev.type == Input::Cancel)
            e.dragging = false;
        else if (e.dragging && (ev.type == Input::Move || ev.type == Input::Up)) {
            auto r = s.bounds(panel);
            auto q = clamp({ev.position.x - e.grab.x, ev.position.y - e.grab.y});
            e.origin = q;
            r.x = q.x;
            r.y = q.y;
            s.set_bounds(panel, r);
            if (ev.type == Input::Up)
                e.dragging = false;
        }
    };
    put(std::move(header));
    icon(41126, panel, {w - 43, 7, 32, 32}, Glyph::Close, tr("settings.close"), [this] {
        command_ui.group.reset();
        command_ui.editor.reset();
        command_ui.choices.clear();
        rebuild = true;
    });
    Widget example{41127, panel, Kind::Panel, {12, 44, w - 24, 40}};
    example.radius = 18;
    example.translucent = preferences_.placement == GlassPlacement::Panels;
    put(std::move(example));
    command_strip(target, 41127, {3, 0, w - 30, 40}, true);
    const float col = std::min(161.f, w * .38f);
    dropdown(41128, panel, {12, 92, col, 32},
             {tr("key_manager.main_menu"), tr("key_manager.pop_up_panels"), tr("key_manager.tool_options"),
              tr("key_manager.tools_2"), tr("key_manager.auto_actions"), tr("key_manager.drawing_colors")},
             editor.category, [this](auto n) {
                 auto& e = *command_ui.editor;
                 e.category = n;
                 e.search.clear();
                 e.scroll = 0;
                 scene().set_vertical_scroll(list, 0, 0);
                 rebuild = true;
             });
    Widget field{search, panel, Kind::TextField, {20 + col, 92, w - col - 65, 32}, 0, editor.search};
    field.tip = field.accessible_name = tr("bar.search");
    field.on_event = [this](auto& s, Id id, const auto& ev) {
        if (!command_ui.editor || ev.type != Input::Change)
            return;
        auto& e = *command_ui.editor;
        e.search = s.get(id).text;
        e.scroll = 0;
        e.focus_search = true;
        s.set_vertical_scroll(list, 0, 0);
        rebuild = true;
    };
    put(std::move(field));
    const bool empty = editor.search.empty();
    icon(41129, panel, {w - 42, 92, 32, 32}, empty ? Glyph::SearchText : Glyph::Close, tr("bar.search"), [this] {
        auto& e = *command_ui.editor;
        e.search.clear();
        e.focus_search = true;
        scene().set_vertical_scroll(list, 0, 0);
        rebuild = true;
    });
    if (std::exchange(editor.focus_search, false))
        scene().focus(search);
    const float width = w - 34;
    const int columns = std::max(2, int(width / 91));
    const float step = width / columns;
    put({list, panel, Kind::Group, {12, 130, w - 24, h - 210}});
    std::vector<std::string> sections;
    std::map<std::string, std::vector<const State::Choice*>> groups;
    for (auto& option : state.choices) {
        if (empty ? option.category != editor.category
                  : !(match(option.title, editor.search) || match(option.section, editor.search) ||
                      match(option.value.action, editor.search)))
            continue;
        if (!groups.contains(option.section))
            sections.push_back(option.section);
        groups[option.section].push_back(&option);
    }
    auto tile = [&](Id id, Id host, Box box, BarItem item, std::string title, bool compact) {
        Widget button{id, host, Kind::Button, box};
        button.tip = button.accessible_name = title;
        button.radius = compact ? 15 : 10;
        const auto lines = compact ? Caption{} : tile_caption(title, box.w - 9);
        button.paint = [this, item, lines, compact](auto& p, Box b) {
            auto c = ui::palette(scene().theme());
            if (compact) {
                bar_preview(p, b, item, c.ink, 18);
                return;
            }
            bar_preview(p, {b.x, b.y + 3, b.w, 26}, item, c.ink, 20);
            auto text = [&](float top, const std::string& line) {
                p.text({b.x + 3, b.y + top, b.w - 6, 15}, line, c.ink, lines.size, ui::Align::Center);
            };
            text(lines.second.empty() ? 36 : 29, lines.first);
            if (!lines.second.empty())
                text(43, lines.second);
        };
        button.on_event = [this, target, item](auto&, Id id, const auto& ev) {
            bar_event(target, {id, none, none}, item, id, ev);
        };
        put(std::move(button));
        if (item.action == "SCORE_MOTIONCHECK" || item.action == "STUDIO_PLAY_PAUSE")
            paper_loop.controls.push_back(id);
    };
    float y = 0;
    for (auto& section : sections) {
        label(dynamic_id++, list, {3, y, width - 6, 25}, section, 12);
        y += 26;
        int column = 0;
        for (auto* opt : groups[section]) {
            tile(dynamic_id++, list, {1 + step * column, y, step - 5, 61}, opt->value, opt->title, false);
            if (++column == columns) {
                column = 0;
                y += 66;
            }
        }
        if (column)
            y += 66;
        y += 4;
    }
    if (sections.empty())
        label(dynamic_id++, list, {0, 12, width, 33}, tr("bar.empty"), 13, ui::Align::Center);
    scene().set_vertical_scroll(list, y + 3, editor.scroll, 66);
    const auto foot = h - 45;
#ifdef RETAS_MOBILE
    const auto hint = tr("bar.touchHint");
#elif defined(__APPLE__)
    const auto hint = tr("bar.cmdHint");
#else
    const auto hint = tr("bar.ctrlHint");
#endif
    label(41130, panel, {14, foot - 31, w - 28, 26}, hint, 11);
    const auto stride = std::min(40.f, (w - 22) / 6);
    auto box = [=](int i) { return Box{12 + stride * i, foot, stride - 4, 32}; };
    tile(41131, panel, box(0), BarItem::divider(), tr("bar.divider"), true);
    tile(41132, panel, box(1), BarItem::ink(ink_colors[ink_index]), tr("bar.addColor"), true);
    color_button(41133, panel, box(2), ink_colors[ink_index], true, [this, target](unsigned color) {
        if (command_ui.editor && command_ui.editor->bar == target)
            bar_add(target, BarItem::ink(color));
    });
    icon(
        41134, panel, box(3), Glyph::Add, tr("bar.join"),
        [this, target] {
            const auto i = command_ui.editor->selected;
            auto items = panels.layout.bars.get(target);
            if (i < items.size() && items[i].kind == BarKind::Colors) {
                items[i].colors.push_back(ink_colors[ink_index]);
                panels.layout.bars.custom(target) = std::move(items);
                bar_changed(target);
            }
        },
        false, selected && items[editor.selected].kind == BarKind::Colors);
    icon(
        41138, panel, box(4), Glyph::Remove, tr("bar.remove"),
        [this, target] {
            auto items = panels.layout.bars.get(target);
            auto& i = command_ui.editor->selected;
            if (i >= items.size())
                return;
            items.erase(items.begin() + i);
            if (i >= items.size())
                i = none;
            panels.layout.bars.custom(target) = std::move(items);
            bar_changed(target);
        },
        false, selected);
    auto reset = [this, target] {
        panels.layout.bars.custom(target).reset();
        command_ui.editor->selected = none;
        command_ui.offsets[2] = 0;
        bar_changed(target);
    };
    const float available = w - 24 - 5 * stride;
    if (available > 102) {
        float span = std::min(available, 144.f);
        button(41139, panel, {w - 12 - span, foot, span, 32}, tr("bar.reset"), reset);
    } else
        icon(41139, panel, box(5), Glyph::Reset, tr("bar.reset"), reset);
}
}  // namespace retas::studio
