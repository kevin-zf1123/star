#include "app.hpp"
#include "tool_palette.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio {
namespace {
bool custom(std::string_view id) {
    return id.starts_with("#class/");
}
bool brushes(std::string_view group) {
    return group == "pen" || group == "brush";
}
}  // namespace

std::string OrbGroup::label() const {
    return custom(tag) ? title : tr(title);
}
std::string toolbox_id(Tool owner, std::string_view name) {
    return "#box/" + tool_code(owner) + "/" + std::string(name);
}
std::optional<Tool> toolbox_owner(std::string_view id) {
    if (!id.starts_with("#box/") || id.size() < 10 || id[9] != '/')
        return std::nullopt;
    return native_tool(id.substr(5, 4));
}
bool palette_binding(std::string_view id) {
    return toolbox_owner(id).has_value() || custom(id);
}
std::string toolbox_title(std::string_view id) {
    auto owner = toolbox_owner(id);
    if (!owner)
        return {};
    if (auto name = id.substr(10); !name.empty())
        return std::string(name);
    switch (*owner) {
    case Tool::Pen:
        return tr("shelf.pen");
    case Tool::Ink:
        return tr("shelf.inkBrush");
    case Tool::Brush:
        return tr("shelf.paintBrush");
    case Tool::Pencil:
        return tr("shelf.pencil");
    default:
        return tool_name(*owner);
    }
}
std::string class_key(std::string_view family) {
    if (custom(family))
        return std::string(family);
    if (brushes(family))
        return tool_code(Tool::Pen);
    return tool_code(orb_group(family, Tool::Pen).tools.front());
}
std::string InputProfile::parent_of(Tool owner, std::string_view name) const {
    if (!box_parent.empty()) {
        auto found = box_parent.find(toolbox_id(owner, name));
        if (found != box_parent.end() &&
            (custom_classes.contains(found->second) || orb_group(found->second, owner).tag == found->second))
            return found->second;
    }
    return orb_group(owner).tag;
}
void InputProfile::populate_tool_bindings() {
    // A secondary engine's existing shortcut is the shortcut of its
    // default box. A primary engine has separate class and box bindings.
    std::set<std::string> existing;
    for (auto& b : tools)
        if (b.subtool.empty())
            existing.insert(b.name);
    auto expose = [&](std::string id) {
        if (existing.insert(id).second)
            tools.push_back({std::move(id)});
    };
    for (const auto& [id, name] : custom_classes)
        expose(id);
    for (const auto& item : subtools)
        if (!item.shelf_group.empty() || class_key(orb_group(item.shelf()).tag) == tool_code(item.shelf()))
            expose(toolbox_id(item.shelf(), item.shelf_group));
}
const OrbGroup& App::palette_group(std::string_view tag, Tool fallback) const {
    auto name = keys.custom_classes.find(tag);
    if (name == keys.custom_classes.end())
        return orb_group(tag, fallback);
    auto& entry = user_groups[name->first];
    auto owner = std::ranges::find_if(keys.box_parent, [&](const auto& pair) { return pair.second == tag; });
    const Tool first = owner != keys.box_parent.end() ? toolbox_owner(owner->first).value_or(fallback) : fallback;
    if (entry.tools.empty() || entry.tools.front() != first || entry.title != name->second)
        entry = {name->first, symbol(first), name->second, {first}};
    return entry;
}
std::vector<const OrbGroup*> App::palette_groups() const {
    auto result = orb_groups(preferences_.liquid);
    for (const auto& [id, title] : keys.custom_classes)
        result.push_back(&palette_group(id, Tool::Pen));
    const auto& order = preferences_.liquid.group_order;
    if (!keys.custom_classes.empty() && !order.empty())
        std::stable_sort(result.begin(), result.end(), [&](auto* l, auto* r) {
            return std::ranges::find(order, l->tag) < std::ranges::find(order, r->tag);
        });
    return result;
}

std::optional<OrbTool> App::palette_choice(std::string_view key) const {
    const auto original = native_tool(key);
    std::optional<Tool> box = toolbox_owner(key);
    std::string name;
    if (box)
        name = key.substr(10);
    else if (original && class_key(orb_group(*original).tag) != key)
        box = original;
    else if (!original && !keys.custom_classes.contains(key))
        return {};
    auto group = box ? keys.parent_of(*box, name) : original ? orb_group(*original).tag : std::string(key);
    std::vector<OrbTool> rows;
    auto append = [&](const OrbGroup& family) {
        for (auto& item : orb_choices(family)) {
            if (box) {
                auto* slot = keys.slot(item.slot);
                if ((slot ? slot->shelf() : item.tool) != *box || (slot ? slot->shelf_group != name : !name.empty()))
                    continue;
            }
            rows.push_back(std::move(item));
        }
    };
    if (!box && brushes(group)) {
        append(orb_group(Tool::Pen));
        append(orb_group(Tool::Brush));
    } else
        append(palette_group(group, Tool::Pen));
    if (rows.empty())
        return {};
    const auto token = box ? toolbox_id(*box, name) : class_key(group);
    if (auto last = keys.last_choice.find(token); last != keys.last_choice.end())
        if (auto i = std::ranges::find(rows, last->second, &OrbTool::key); i != rows.end())
            return *i;
    if (!box && brushes(group)) {
        auto desired = last_brush();
        if (auto i = std::ranges::find_if(rows,
                                          [&](auto& t) { return t.tool == desired && t.slot == keys.current(t.tool); });
            i != rows.end())
            return *i;
    }
    for (auto& item : rows)
        if (item.slot == keys.current(item.tool))
            return item;
    return rows.front();
}
void App::select_palette(std::string_view key) {
    auto target = palette_choice(key);
    if (!target)
        return;
    choose_tool(target->tool, target->slot);
    if (!panels.layout.liquid) {
        auto id = panels.target(Panel::Subtools);
        if (id && panels.layout.panels.at(id).toolbox.empty()) {
            panels.layout.panels.at(id).shelf_seen.clear();
            if (!panels.shown(id))
                show_panel(Panel::Subtools);
        } else if (!id)
            open_shelf();
    }
}

void App::move_toolbox(const ShelfBox& box, std::string destination) {
    if (gesture || helper_drag || input_error)
        return;
    const auto id = toolbox_id(box.owner, box.name);
    const auto from = keys.parent_of(box.owner, box.name);
    if (from == destination || (brushes(from) && brushes(destination)))
        return;
    if (!destination.empty() && !keys.custom_classes.contains(destination) &&
        orb_group(destination, Tool::Pen).tag != destination)
        return;
    auto ordered = orb_choices(palette_group(from, box.owner), true);
    std::vector<std::string> moved;
    for (const auto& item : ordered) {
        const auto* s = keys.slot(item.slot);
        if (s ? s->shelf() == box.owner && s->shelf_group == box.name : item.tool == box.owner && box.name.empty())
            moved.push_back(item.key());
    }
    if (moved.empty())
        return;
    auto done = input_checkpoint(EditKind::Bindings, true);
    if (destination.empty()) {
        if (custom(from) &&
            std::ranges::count_if(keys.box_parent, [&](const auto& row) { return row.second == from; }) == 1)
            return;
        unsigned index = 1;
        do {
            destination = "#class/" + std::to_string(index++);
        } while (keys.custom_classes.contains(destination));
        keys.custom_classes.emplace(destination, toolbox_title(id));
    }
    if (brushes(destination) && brushes(orb_group(box.owner).tag))
        destination = orb_group(box.owner).tag;
    if (destination == orb_group(box.owner).tag)
        keys.box_parent.erase(id);
    else
        keys.box_parent[id] = destination;
    auto& prefs = preferences_.liquid;
    for (const auto& key : moved) {
        std::erase(prefs.child_order[from], key);
        auto& list = prefs.child_order[destination];
        std::erase(list, key);
        list.push_back(key);
    }
    if (custom(from) && std::ranges::none_of(keys.box_parent, [&](const auto& row) { return row.second == from; })) {
        keys.custom_classes.erase(from);
        keys.tool_symbols.erase(from);
        keys.last_choice.erase(from);
        std::erase_if(keys.tools, [&](const auto& b) { return b.name == from; });
        std::erase(prefs.group_order, from);
        prefs.child_order.erase(from);
        for (auto& [_, panel] : panels.layout.panels)
            if (panel.toolbox == from)
                panel.toolbox = destination;
        for (auto& [_, orb] : panels.layout.orbs)
            if (orb.tool_group == from)
                orb.tool_group = destination;
        if (liquid.unpinned_group == from)
            liquid.unpinned_group = destination;
    }
    keys.populate_tool_bindings();
    select_palette(id);
    queue_input_settings();
    if (!opts.settings.empty() && !settings_error)
        preferences_.save(opts.settings);
    panels.changed = rebuild = true;
    if (done)
        done();
}

void tool_mark(ui::Painter& p, ui::Rect r, const ToolSymbol& style, Glyph fallback, ui::Color ink, float size) {
    if (style.background) {
        auto bg = ui::Color::rgb(*style.background, ink.a);
        const float extent = std::min({r.w - 1, r.h - 1, size * 1.47f});
        if (extent > 0)
            p.box({r.x + (r.w - extent) / 2, r.y + (r.h - extent) / 2, extent, extent}, bg, extent * .32f);
        const auto luma = .299f * bg.r + .587f * bg.g + .114f * bg.b;
        ink = ui::Color::rgb(luma > .56f ? 0x121b25 : 0xffffff, ink.a);
    }
    glyph(p, r, style.icon ? symbol(*style.icon) : fallback, ink, size);
}

void App::tool_symbol_menu(ui::Id id, ui::Point at, std::string key, Tool fallback) {
    const auto style = mark_for(keys, key);
    std::vector<ui::MenuItem> items;
    for (auto* group : orb_groups(preferences_.liquid)) {
        auto& row = items.emplace_back();
        row.title = group->label();
        for (auto t : group->tools)
            row.children.push_back({tool_name(t), tool_code(t), {}, true, t == style.icon.value_or(fallback)});
        if (row.children.size() == 1)
            row = ui::MenuItem(std::move(row.children.front()));
    }
    std::vector<ui::MenuItem> menu{{tr("shelf.iconShape"), {}, {}, true, false, std::move(items)},
                                   {tr("shelf.iconColor"), "color"},
                                   {tr("shelf.clearIconColor"), "noColor", {}, bool(style.background)},
                                   {tr("shelf.resetIcon"), "reset", {}, bool(style.background || style.icon)}};
    if (toolbox_owner(key))
        menu.push_back({tr("shelf.detachBox"), "detach"});
    auto save = [this, key](ToolSymbol next) {
        auto done = input_checkpoint(EditKind::Bindings, true);
        if (!next.icon && !next.background)
            keys.tool_symbols.erase(key);
        else
            keys.tool_symbols[key] = next;
        queue_input_settings();
        rebuild = true;
        if (done)
            done();
    };
    scene().context_menu(id, at, std::move(menu), [this, key, style, save](std::string_view value) {
        auto next = style;
        if (value == "color") {
            choose_color(style.background.value_or(0x83b5de), false, [next, save](unsigned rgb) mutable {
                next.background = rgb;
                save(next);
            });
            return;
        }
        if (value == "detach") {
            if (auto tool = toolbox_owner(key))
                move_toolbox({*tool, key.substr(10)}, {});
            return;
        }
        if (value == "reset")
            next = {};
        else if (value == "noColor")
            next.background.reset();
        else if (auto tool = native_tool(value))
            next.icon = tool;
        else
            return;
        save(next);
    });
}

void App::toolbox_handle(ui::Widget& tab, ShelfBox box) {
    tab.context_menu = true;
    tab.tip += "  ·  " + tr("shelf.dragBox");
    struct Press {
        std::optional<ui::Point> down;
        bool moved{};
    };
    tab.on_event = [this, box, prior = std::move(tab.on_event),
                    press = std::make_shared<Press>()](ui::Scene& s, ui::Id id, const ui::Event& e) {
        using enum ui::Input;
        auto& [down, moved] = *press;
        if (e.type == Context) {
            tool_symbol_menu(id, e.position, toolbox_id(box.owner, box.name), box.owner);
            return;
        }
        if (e.type == Down) {
            down = e.position;
            moved = false;
        } else if (e.type == Action && moved) {
            moved = false;
            return;
        } else if (e.type == Cancel || e.type == Blur) {
            down.reset();
            if (moving_box) {
                moving_box.reset();
                shelf_hover = {};
                s.invalidate();
            }
        } else if (down && (e.type == Move || e.type == Up)) {
            if (moved || std::hypot(e.position.x - down->x, e.position.y - down->y) > ui::drag_threshold(e.device)) {
                s.claim_drag();
                moved = true;
                const auto [surface, pt] = drop_position(e);
                const auto hit = s.hit(pt, surface);
                std::optional<std::string> landing;
                ui::Id target{};
                if (auto choice = class_targets.find(hit); choice != class_targets.end()) {
                    landing = choice->second;
                    target = hit;
                } else if (auto slot = shelf_targets.find(hit); slot != shelf_targets.end() && slot->second.group) {
                    landing = slot->second.group->tag;
                    target = hit;
                } else {
                    for (auto body : panels.all(ToolsBody)) {
                        if (!s.contains(body) || s.surface_of(body) != surface || !s.bounds(body).contains(pt))
                            continue;
                        auto parent = s.get(body).parent;
                        if (hit == body || hit == parent || !hit) {
                            landing.emplace();
                            target = body;
                        }
                    }
                }
                moving_box = std::pair{box, pt};
                shelf_hover = {};
                shelf_hover.target = target;
                if (e.type == Up) {
                    moving_box.reset();
                    shelf_hover = {};
                    down.reset();
                    if (landing)
                        move_toolbox(box, *landing);
                }
                s.invalidate();
                return;
            }
            if (e.type == Up)
                down.reset();
        }
        if (prior)
            prior(s, id, e);
    };
}

}  // namespace retas::studio
