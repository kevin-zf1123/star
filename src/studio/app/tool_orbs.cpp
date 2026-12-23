#include "app.hpp"
#include "panel_rows.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio {
namespace {
using Id = ui::Id;
const OrbGroup families[] = {
    {"pen", Glyph::Pen, "brush.unified", {Tool::Pen, Tool::Ink}},
    {"eraser", Glyph::Eraser, "cursor.eraser", {Tool::Eraser}},
    {"brush", Glyph::Brush, "cursor.brush", {Tool::Brush, Tool::Pencil}},
    {"correct", Glyph::Width, "cursor.correct", {Tool::Width, Tool::Join, Tool::Smooth, Tool::Push}},
    {"points", Glyph::Curve, "inspection.control_points", {Tool::Inspect}},
    {"shape", Glyph::Shape, "liquid.figures", {Tool::Line, Tool::Curve, Tool::Shape, Tool::Polyline, Tool::Text}},
    {"selection",
     Glyph::Rectangle,
     "liquid.select_group",
     {Tool::Rectangle, Tool::Wand, Tool::Trace, Tool::SelectLine, Tool::Transform, Tool::Object}},
    {"fill", Glyph::Bucket, "cursor.fill", {Tool::Bucket, Tool::Dropper, Tool::Dust}},
    {"move", Glyph::Move, "liquid.move_group", {Tool::Move, Tool::LightMove}},
    {"mix", Glyph::ColorMix, "studioTools.mix", {Tool::Mix}},
    {"liquify", Glyph::Liquify, "studioTools.liquify", {Tool::Liquify}},
    {"fillRegion", Glyph::FillArea, "studioTools.fillRegion", {Tool::FillRegion}},
    {"gradient", Glyph::GradientRamp, "studioTools.gradient", {Tool::Gradient}},
    {"selectRegion", Glyph::Lasso, "studioTools.selectRegion", {Tool::SelectRegion}},
    {"ruler", Glyph::Ruler, "studioTools.ruler", {Tool::Ruler}},
    {"clone", Glyph::Stamp, "studioTools.clone", {Tool::Clone}},
    {"dot", Glyph::PixelPen, "studioTools.dot", {Tool::Dot}},
    {"figures", Glyph::FigureTools, "studioTools.figures", {Tool::Figure}},
    {"comic", Glyph::SpeechBubble, "studioTools.comic", {Tool::Comic}},
    {"effects", Glyph::Starburst, "studioTools.effects", {Tool::Effects}},
    {"redraw", Glyph::Retrace, "studioTools.redraw", {Tool::Redraw}},
    {"pickLayer", Glyph::PickLayer, "studioTools.pickLayer", {Tool::LayerPick}},
    {"hand", Glyph::Pan, "liquid.view_group", {Tool::Hand, Tool::Zoom, Tool::Rotate}},
};
template <class T, class Key> void ordered(std::vector<T>& values, const std::vector<std::string>& ids, Key key) {
    if (ids.empty())
        return;
    std::map<std::string, std::size_t> positions;
    for (auto& id : ids)
        positions.try_emplace(id, positions.size());
    auto position = [&](const auto& value) {
        auto f = positions.find(key(value));
        return f == positions.end() ? positions.size() : f->second;
    };
    std::stable_sort(values.begin(), values.end(),
                     [&](const auto& a, const auto& b) { return position(a) < position(b); });
}
}  // namespace
std::string OrbTool::key() const {
    return slot.empty() ? "tool/" + tool_code(tool) : "preset/" + slot;
}
const OrbGroup& orb_group(Tool tool) {
    for (auto& f : families)
        if (std::ranges::find(f.tools, tool) != f.tools.end())
            return f;
    throw std::logic_error("Missing tool family");
}
const OrbGroup& orb_group(std::string_view tag, Tool fallback) {
    for (auto& f : families)
        if (f.tag == tag)
            return f;
    return orb_group(fallback);
}
std::vector<const OrbGroup*> orb_groups(const LiquidSettings& preferences) {
    std::vector<const OrbGroup*> groups;
    for (auto& g : families)
        groups.push_back(&g);
    ordered(groups, preferences.group_order, [](auto* g) { return g->tag; });
    return groups;
}
const OrbGroup& App::tool_family(Tool t, std::string_view preset) const {
    auto* slot = keys.slot(preset.empty() ? keys.current(t) : preset);
    auto owner = slot && slot->tool == t ? slot->shelf() : t;
    return palette_group(keys.parent_of(owner, slot ? slot->shelf_group : std::string_view{}), owner);
}
const OrbGroup& App::shelf_family(const PanelView& view) const {
    return view.toolbox.empty() ? tool_family(options.tool) : palette_group(view.toolbox, options.tool);
}
const OrbGroup& App::orb_family(Id id) const {
    auto f = panels.layout.orbs.find(id);
    if (f == panels.layout.orbs.end())
        return tool_family(options.tool);
    if (!f->second.tool_group.empty())
        return palette_group(f->second.tool_group, options.tool);
    // A fixed ball is a separate selector. Keep the main brush reachable
    // while a hand or line correction from another ball is active.
    const auto& selected = tool_family(options.tool);
    if (!liquid.unpinned_group.empty() && std::ranges::any_of(panels.layout.orbs, [&](const auto& entry) {
            return entry.second.tool_group == selected.tag;
        }))
        return palette_group(liquid.unpinned_group, options.tool);
    return selected;
}
std::vector<OrbTool> App::orb_choices(const OrbGroup& group, bool all) const {
    std::vector<OrbTool> items;
    // Keep native shortcuts and recipes on their original engines. The
    // palette and the floating ring share this separate presentation order.
    std::set<Tool> registered;
    for (auto& preset : keys.subtools)
        registered.insert(preset.tool);
    auto owners = group.tools;
    for (const auto& [id, parent] : keys.box_parent)
        if (parent == group.tag)
            if (auto owner = toolbox_owner(id); owner && std::ranges::find(owners, *owner) == owners.end())
                owners.push_back(*owner);
    for (auto tool : owners) {
        for (const auto& preset : keys.subtools)
            if (preset.shelf() == tool && (all || preset.selectable()) &&
                keys.parent_of(tool, preset.shelf_group) == group.tag)
                items.push_back({preset.tool, preset.id, display_title(preset.title)});
        if (!registered.contains(tool) && native_output(tool) && tool != Tool::Ink && (all || tool_choice(tool)) &&
            !keys.removed_defaults.contains(native_output(tool)->id) && keys.parent_of(tool) == group.tag)
            items.push_back({tool, {}, tool_name(tool)});
    }
    auto order = preferences_.liquid.child_order.find(group.tag);
    if (order != preferences_.liquid.child_order.end()) {
        // A legacy tool without any preset used its tool code. Resolve that
        // saved key to the initial preset while keeping explicitly sorted IDs.
        auto ids = order->second;
        for (auto& key : ids)
            if (key.starts_with("tool/")) {
                auto t = native_tool(key.substr(5));
                auto* initial = t ? native_output(*t) : nullptr;
                if (initial && keys.slot(initial->id))
                    key = "preset/" + std::string(initial->id);
            }
        ordered(items, ids, [](auto& item) { return item.key(); });
    }
    for (std::size_t i = 0; i < items.size(); ++i)
        items[i].ordinal = i + 1;
    return items;
}
OrbTool App::orb_member(const OrbGroup& group) const {
    auto selected = orb_choices(group);
    if (selected.empty())
        return {group.tools.front(), {}, group.label()};
    auto lookup = [&](Tool t, std::string_view id) -> const OrbTool* {
        for (auto& item : selected)
            if (item.tool == t && item.slot == id)
                return &item;
        return nullptr;
    };
    if (auto on = lookup(options.tool, keys.current(options.tool)))
        return *on;
    if (auto it = liquid.last_member.find(group.tag); it != liquid.last_member.end())
        if (auto last = lookup(it->second.tool, it->second.slot))
            return *last;
    for (auto t : group.tools)
        if (auto on = lookup(t, keys.current(t)))
            return *on;
    return selected.front();
}
std::vector<OrbTool> App::orb_children(Id view) const {
    const auto& group = orb_family(view);
    auto choices = orb_choices(group);
    if (choices.size() <= 4)
        return choices;
    auto current = orb_member(group).key();
    auto it = std::ranges::find(choices, current, &OrbTool::key);
    auto selected = it == choices.end() ? 0 : std::size_t(it - choices.begin());
    auto start = std::min(selected > 1 ? selected - 1 : 0, choices.size() - 4);
    return {choices.begin() + start, choices.begin() + start + 4};
}
Tool App::last_brush() const {
    if (options.tool == Tool::Pen || options.tool == Tool::Ink || options.tool == Tool::Pencil ||
        options.tool == Tool::Brush)
        return options.tool;
    if (liquid.last_brush && tool_choice(*liquid.last_brush))
        return *liquid.last_brush;
    if (options.erase_ink && tool_choice(Tool::Ink))
        return Tool::Ink;
    if (tool_choice(Tool::Pen))
        return Tool::Pen;
    if (tool_choice(Tool::Ink))
        return Tool::Ink;
    return Tool::Brush;
}
void App::choose_orb_member(Id id, const OrbTool& item) {
    if (!tool_choice(item.tool, item.slot)) {
        message(tr("commands.tool_unavailable_for_this_drawing_or_mode"));
        return;
    }
    if (auto i = panels.layout.orbs.find(id); i != panels.layout.orbs.end()) {
        if (!i->second.tool_group.empty())
            i->second.tool_group = tool_family(item.tool, item.slot).tag;
        liquid.active = id;
    }
    liquid.tap.reset();
    choose_tool(item.tool, item.slot);
    panels.changed = rebuild = true;
}
void App::pin_orb(const OrbGroup& group, ui::Point at) {
    if (!panels.layout.liquid)
        set_compact(true);
    place_orb(Panel::Tools, at);
    panels.layout.orbs.at(liquid.active).tool_group = group.tag;
    panels.changed = rebuild = true;
}
void App::order_orbs(float w, float h) {
    auto& prefs = preferences_.liquid;
    auto groups = palette_groups();
    std::vector<std::string> titles{tr("orb.groups"), tr("orb.cycle")};
    std::vector<std::string> keys_list{"", "cycle"};
    for (auto* group : groups) {
        titles.emplace_back(group->label());
        keys_list.push_back(group->tag);
    }
    auto selected = std::ranges::find(keys_list, liquid.order_group);
    if (selected == keys_list.end()) {
        liquid.order_group.clear();
        selected = keys_list.begin();
    }
    dropdown(14641, Dlg, {18, 98, w - 36, 34}, std::move(titles), selected - keys_list.begin(),
             [this, keys_list](auto n) {
                 liquid.order_group = keys_list.at(n);
                 liquid.order_scroll = 0;
                 rebuild = true;
             });
    const bool group_page = liquid.order_group.empty();
    const bool cycle = liquid.order_group == "cycle";
    std::vector<std::string> ids, names;
    std::vector<Glyph> icons;
    if (group_page) {
        for (auto* family : groups) {
            ids.push_back(family->tag);
            names.push_back(family->label());
            icons.push_back(family->icon);
        }
    } else if (cycle) {
        ids = prefs.subtools ? prefs.presets : prefs.tools;
        if (prefs.subtools && ids.empty())
            for (const auto& slot : keys.subtools)
                ids.push_back(slot.id);
        for (const auto& key : ids) {
            auto* slot = keys.slot(key);
            auto tool = native_tool(key);
            names.push_back(slot ? display_title(slot->title) : tool ? tool_name(*tool) : key);
            icons.push_back(slot ? symbol(slot->tool) : tool ? symbol(*tool) : Glyph::Info);
        }
    } else {
        for (const auto& member : orb_choices(palette_group(liquid.order_group, options.tool), true)) {
            ids.push_back(member.key());
            icons.push_back(symbol(member.tool));
            names.push_back(member.title);
        }
    }
    auto list = std::make_shared<PanelRows>();
    list->move = [this, ids, group_page, cycle, group = liquid.order_group](auto from, auto to) {
        if (from.gap >= ids.size() || to.gap > ids.size() || from.gap == to.gap || from.gap + 1 == to.gap)
            return;
        auto order = ids;
        auto item = order.at(from.gap);
        order.erase(order.begin() + from.gap);
        order.insert(order.begin() + to.gap - (from.gap < to.gap), std::move(item));
        auto& p = preferences_.liquid;
        if (group_page)
            p.group_order = std::move(order);
        else if (cycle)
            (p.subtools ? p.presets : p.tools) = std::move(order);
        else
            p.child_order[group] = std::move(order);
        liquid.order_scroll = scene().scroll_y(14642);
        rebuild = true;
    };
    const float width = w - 36, pitch = 43, height = std::max(44.f, h - 245);
    put({14642, Dlg, ui::Kind::Group, {18, 143, width, height}});
    list->lanes[0] = {14642, {0}, true};
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const float y = i * pitch;
        auto x = width - (group_page ? 121 : 86);
        ui::Widget line{dynamic_id++, 14642, ui::Kind::Button, {0, y, x, 39}};
        line.plain = true;
        line.tip = tr("orb.sort_help");
        line.accessible_name = names[i];
        line.paint = [this, name = names[i], icon = icons[i]](auto& p, ui::Rect b) {
            auto c = ui::palette(scene().theme());
            glyph(p, {b.x, b.y, 31, b.h}, icon, c.ink, 19);
            p.text({b.x + 34, b.y, b.w - 62, b.h}, name, c.ink, 13);
            glyph(p, {b.x + b.w - 24, b.y, 24, b.h}, Glyph::Drag, c.secondary, 16);
        };
        list->attach(line, {0, i});
        put(std::move(line));
        list->lanes[0].edges.push_back(y + pitch);
        auto step = [list, i](std::size_t gap) { list->move({0, i}, {0, gap}); };
        icon(
            dynamic_id++, 14642, {x, y, 34, 38}, Glyph::Up, tr("key_manager.move_up"),
            [step, i] {
                if (i)
                    step(i - 1);
            },
            false, i > 0, 15);
        icon(
            dynamic_id++, 14642, {x + 35, y, 34, 38}, Glyph::Down, tr("key_manager.move_down"),
            [step, i] { step(i + 2); }, false, i + 1 < ids.size(), 15);
        if (group_page) {
            auto* group = groups[i];
            auto it = std::ranges::find_if(panels.layout.orbs,
                                           [&](auto& pair) { return pair.second.tool_group == group->tag; });
            auto pinned = it == panels.layout.orbs.end() ? 0 : it->first;
            icon(
                dynamic_id++, 14642, {x + 70, y, 34, 38}, Glyph::Pin, tr(pinned ? "orb.unpin" : "orb.pin"),
                [this, pinned, group] {
                    liquid.order_scroll = scene().scroll_y(14642);
                    if (pinned) {
                        panels.layout.close(pinned);
                        panels.changed = rebuild = true;
                        return;
                    }
                    auto safe = liquid.free.empty() ? scene().viewport() : liquid.free;
                    ui::Point best{};
                    float clearance = -1;
                    // Prefer a free edge, even when several tools were just pinned.
                    for (float x : {.06f, .94f})
                        for (float y : {.5f, .28f, .72f, .12f, .88f}) {
                            ui::Point trial{safe.x + safe.w * x, safe.y + safe.h * y};
                            float distance = safe.w + safe.h;
                            for (const auto& [_, orb] : panels.layout.orbs) {
                                const auto p = orb_point(safe, orb);
                                distance = std::min(distance, std::hypot(p.x - trial.x, p.y - trial.y) - orb.radius);
                            }
                            if (distance > clearance) {
                                best = trial;
                                clearance = distance;
                            }
                        }
                    pin_orb(*group, best);
                },
                pinned != 0, true, 17);
        }
    }
    put(list->overlay(scene(), dynamic_id++, 14642, {0, 0, width, pitch * ids.size()}));
    scene().set_vertical_scroll(14642, pitch * ids.size(), liquid.order_scroll, pitch);
    label(14643, Dlg, {18, h - 97, width, 25}, tr(group_page ? "orb.pin_help" : "orb.sort_help"), 12);
}
}  // namespace retas::studio
