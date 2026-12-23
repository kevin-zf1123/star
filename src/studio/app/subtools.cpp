#include "app.hpp"
#include "tool_palette.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Widget;
using ui::Kind;
using Box = ui::Rect;
using enum Glyph;
constexpr Id pane = 26700, groupChoice = 26701, groupPin = 26702, shelfEdit = 26703, shelfApply = 26704,
             shelfCancel = 26705, shelfTabs = 26720, shelfActions = 26760;
constexpr auto end_of_list = std::numeric_limits<std::size_t>::max();

std::string copy_title(const InputProfile& keys, const std::string& title) {
    auto root = title + " " + tr("studioTools.suffix");
    auto attempt = root;
    for (unsigned n = 2;
         std::ranges::any_of(keys.subtools, [&](const auto& row) { return display_title(row.title) == attempt; }); ++n)
        attempt = root + " (" + std::to_string(n) + ")";
    return attempt;
}
std::string shelf_drag_hint(const InputProfile& p) {
    auto value = tr("shelf.drag");
    if (auto at = value.find("{key}"); at != std::string::npos)
        value.replace(at, 5, p.modifier_name(p.clone_mask));
    return value;
}
bool drawing_class(const OrbGroup& group) {
    return group.tag == "pen" || group.tag == "brush";
}
std::string box_title(Tool owner) {
    switch (owner) {
    case Tool::Pen:
        return tr("shelf.pen");
    case Tool::Ink:
        return tr("shelf.inkBrush");
    case Tool::Brush:
        return tr("shelf.paintBrush");
    case Tool::Pencil:
        return tr("shelf.pencil");
    default:
        return tool_name(owner);
    }
}
void finish_edit(PanelView& panel) {
    panel.shelf_edit = panel.shelf_new = panel.shelf_remove = false;
    panel.shelf_text.clear();
    panel.shelf_pending.clear();
}
}  // namespace

void App::select_shelf(Tool t) {
    // The full toolbar has one drawing class. Keep the independent compact
    // rings, keyboard bindings and the underlying stroke engines intact.
    if (t == Tool::Pen) {
        auto preferred = last_brush();
        if ((preferred == Tool::Brush || preferred == Tool::Pencil) && drawing_class(tool_family(preferred)) &&
            tool_choice(preferred))
            t = preferred;
        else if (orb_choices(orb_group(t)).empty())
            t = Tool::Brush;
    }
    const auto& group = orb_group(t);
    auto available = orb_choices(group);
    if (available.empty()) {
        open_shelf();
        return;
    }
    // Dedicated toolbar buttons such as Join and Smooth share a satellite
    // group but still choose their respective tools with a single click.
    auto last = orb_member(group);
    if (t == Tool::Pen && (last.tool == Tool::Pen || last.tool == Tool::Ink) &&
        !liquid.last_member.contains(group.tag) && !(options.tool == Tool::Pen || options.tool == Tool::Ink)) {
        auto preferred = drawing_tool();
        for (const auto& item : available)
            if (item.tool == preferred && item.slot == keys.current(preferred)) {
                last = item;
                break;
            }
    }
    if (group.tools.size() > 1 && t != Tool::Pen) {
        auto preferred = std::ranges::find_if(available, [&](auto& item) {
            auto* slot = keys.slot(item.slot);
            return (slot ? slot->shelf() : item.tool) == t && item.slot == keys.current(item.tool);
        });
        if (preferred == available.end())
            preferred = std::ranges::find_if(available, [&](auto& item) {
                auto* slot = keys.slot(item.slot);
                return (slot ? slot->shelf() : item.tool) == t;
            });
        if (preferred != available.end())
            last = *preferred;
    }
    choose_tool(last.tool, last.slot);
    if (!panels.layout.liquid) {
        auto id = panels.target(Panel::Subtools);
        if (id && panels.layout.panels.at(id).toolbox.empty()) {
            panels.layout.panels.at(id).shelf_seen.clear();
            if (!panels.shown(id))
                show_panel(Panel::Subtools);
        } else if (!id && drawing_class(group))
            open_shelf();
    }
}

void App::open_shelf(bool details) {
    if (details) {
        if (popup_view)
            close_popup_panel();
        show_panel(Panel::ToolDetail);
    } else if (panels.layout.liquid)
        show_popup_panel(Panel::Subtools);
    else
        show_panel(Panel::Subtools);
}
void App::open_slot_editor(const OrbTool& item) {
    open_tool_manager();
    if (auto& edit = key_editor) {
        edit->editing_group = item.tool;
        edit->editing_subtool = item.slot;
        edit->search_text.clear();
        edit->applied_search.clear();
    }
}

ui::Picture App::shelf_picture(const Subtool& slot) {
    const auto& style = slot.target() == Tool::Ink ? slot.options.ink_style : slot.options.process.outline;
    if (!style)
        return {};
    auto& entry = shelf_samples[slot.id];
    if (entry.style.lock() != style) {
        entry = {};
        entry.style = style;
    }
    entry.used = ++shelf_tick;
    if (!entry.picture && !entry.failed && sampling_item.style != style &&
        !std::ranges::any_of(sample_queue, [&](const auto& item) { return item.id == slot.id; }))
        sample_queue.push_back({slot.id, style});
    return entry.picture;
}
void App::poll_shelf_samples() {
    using namespace std::chrono_literals;
    if (sampling.valid()) {
        if (sampling.wait_for(0s) != std::future_status::ready)
            return;
        auto request = std::exchange(sampling_item, {});
        ui::Picture result;
        try {
            result = sampling.get();
        } catch (const std::exception&) {
        }
        if (auto f = shelf_samples.find(request.id);
            f != shelf_samples.end() && f->second.style.lock() == request.style) {
            f->second.picture = std::move(result);
            f->second.failed = !f->second.picture;
            for (Id local : {pane, Id(26808)})
                for (auto host : panels.all(local))
                    if (scene().contains(host))
                        scene().invalidate(host);
        }
    }
    // Keep one low priority sample job, and only enqueue rows that the
    // painter actually saw. Long brush lists must not pin all tip textures.
    while (shelf_samples.size() > 40) {
        auto old = std::ranges::min_element(shelf_samples, {}, [](auto& e) { return e.second.used; });
        shelf_samples.erase(old);
    }
    while (!sample_queue.empty() && !gesture && !playing && !motion) {
        auto next = std::move(sample_queue.front());
        sample_queue.pop_front();
        auto it = shelf_samples.find(next.id);
        if (it == shelf_samples.end() || it->second.style.lock() != next.style || it->second.picture)
            continue;
        try {
            sampling = std::async(std::launch::async, [style = next.style] { return material_sample(*style); });
            sampling_item = std::move(next);
        } catch (const std::exception&) {
            it->second.failed = true;
        }
        break;
    }
}

void App::shelf_drop(const OrbTool& item, const OrbGroup& target, std::size_t gap, bool copy,
                     std::optional<ShelfBox> box) {
    if (gesture || helper_drag || input_error)
        return;
    const auto& source = tool_family(item.tool, item.slot);
    auto before = orb_choices(source, true);
    auto where = std::ranges::find(before, item.key(), &OrbTool::key);
    if (where == before.end())
        return;
    const auto from = std::size_t(where - before.begin());
    auto dest = target.tag == source.tag ? before : orb_choices(target, true);
    const auto there = std::min(gap, dest.size());
    const auto* original = keys.slot(item.slot);
    const bool relocate = box && (box->owner != (original ? original->shelf() : item.tool) ||
                                  box->name != (original ? original->shelf_group : std::string{}));
    if (!copy && !relocate && source.tag == target.tag && (there == from || there == from + 1))
        return;
    keys.store_tools(options);
    auto* slot = item.slot.empty() ? keys.ensure_slot(item.tool, options) : keys.edit_slot(item.slot);
    if (!slot || !slot->original()) {
        message(tr("toolIO.inactive"));
        return;
    }
    std::string id = slot->id;
    const auto key = "preset/" + id;
    if (item.slot.empty()) {
        before[from].slot = id;
        if (source.tag == target.tag)
            dest[from].slot = id;
    }
    if (copy) {
        if (slot->owns_tip() && (!slot->options.ink_style || !brush_book.ready || brush_book.protected_file)) {
            message(tr("brush.invalid"));
            return;
        }
        id = keys.duplicate_tool(id, copy_title(keys, display_title(slot->title)));
        slot = keys.edit_slot(id);
        if (slot->owns_tip()) {
            write_brush_override(slot->as_preset());
            brush_book.save();
        }
    }
    if (box) {
        slot->toolbox = box->owner;
        slot->shelf_group = std::move(box->name);
    } else if (source.tag != target.tag) {
        slot->toolbox = orb_group(slot->tool).tag == target.tag ? std::nullopt : std::optional(target.tools.front());
        slot->shelf_group.clear();
    }
    auto& order = preferences_.liquid.child_order;
    auto assign = [&](auto& records, const std::string& box) {
        auto& group = order[box];
        group.clear();
        for (auto& member : records)
            group.push_back(member.key());
    };
    auto pos = there;
    if (!copy) {
        if (source.tag == target.tag) {
            dest.erase(dest.begin() + from);
            if (from < pos)
                --pos;
        } else {
            before.erase(before.begin() + from);
            assign(before, source.tag);
        }
    }
    OrbTool moved{item.tool, id, display_title(slot->title)};
    dest.insert(dest.begin() + pos, moved);
    assign(dest, target.tag);
    if (!copy && source.tag != target.tag) {
        if (auto previous = liquid.last_member.find(source.tag);
            previous != liquid.last_member.end() && previous->second.key() == key)
            liquid.last_member.erase(previous);
    }
    liquid.last_member[target.tag] = moved;
    if (slot->selectable())
        choose_tool(slot->tool, id);
    queue_input_settings();
    panels.changed = rebuild = true;
    if (!opts.settings.empty() && !settings_error)
        preferences_.save(opts.settings);
    message(tr(copy ? "shelf.copied" : "shelf.moved") + "  " + target.label());
}

void App::rename_shelf_item(const OrbTool& item, std::string name, bool create) {
    if (name.empty() || name.find_first_not_of(" \t\r\n") == std::string::npos) {
        message(tr("shelf.name"));
        return;
    }
    if (gesture || helper_drag || input_error)
        return;
    keys.store_tools(options);
    const bool empty = create && item.slot.empty() && orb_choices(orb_group(item.tool), true).empty();
    Subtool* slot = nullptr;
    if (empty) {
        auto* desc = native_output(item.tool);
        if (!desc)
            for (const auto& r : recipes())
                if (r.tool == item.tool) {
                    desc = &r;
                    break;
                }
        if (!desc || item.tool == Tool::Ink) {
            message(tr("toolIO.inactive"));
            return;
        }
        // Moving or removing the last item does not leave a hidden preset.
        // Start a new identity from the engine's factory settings in this box.
        auto base = std::string(desc->id) + "/";
        std::size_t n = 1;
        while (keys.slot(base + std::to_string(n)))
            ++n;
        auto id = base + std::to_string(n);
        keys.subtools.push_back({id, name, item.tool, {}, std::string(desc->id)});
        slot = &keys.subtools.back();
        slot->options.process = ProcessSettings::from(*desc);
        if (line_correction(item.tool))
            keys.init_correction(*slot, item.tool, options);
        keys.tools.push_back({tool_code(item.tool), 0, 0, {}, id});
    } else
        slot = item.slot.empty() ? keys.ensure_slot(item.tool, options) : keys.edit_slot(item.slot);
    if (!slot || !slot->original()) {
        message(tr("toolIO.inactive"));
        return;
    }
    if (slot->owns_tip() && (!slot->options.ink_style || !brush_book.ready || brush_book.protected_file)) {
        message(tr("brush.invalid"));
        return;
    }
    if (create && !empty) {
        auto id = keys.duplicate_tool(slot->id, name);
        slot = keys.edit_slot(id);
        const auto* output = slot->output();
        auto input = slot->options.process.input;
        auto material = slot->material;
        auto style = slot->options.ink_style;
        auto saved = slot->options.ink_title;
        slot->quick.clear();
        slot->stored.clear();
        slot->options = StrokeOptions{};
        slot->options.process = ProcessSettings::from(*output);
        slot->material_size = 0;
        slot->options.ink_style = style;
        slot->options.ink_title = saved;
        slot->configure(*output, input);
        if (!material.empty())
            if (auto* ink = keys.slot(material))
                slot->bind_material(*ink);
        if (line_correction(slot->target()))
            keys.init_correction(*slot, slot->target(), options);
    }
    slot->title = std::move(name);
    const auto id = slot->id;
    if (slot->owns_tip()) {
        slot->options.ink_title = slot->title;
        write_brush_override(slot->as_preset());
        brush_book.save();
    }
    if (create && slot->selectable())
        choose_tool(slot->tool, id);
    queue_input_settings();
    panels.changed = rebuild = true;
    if (create)
        open_slot_editor({slot->tool, id, slot->title});
}

void App::remove_shelf_item(const OrbTool& item) {
    if (gesture || helper_drag || input_error)
        return;
    auto* slot = keys.slot(item.slot);
    if (!slot)
        return;
    if (slot->owns_tip() && (!brush_book.ready || brush_book.protected_file || brush_book.factory.empty() ||
                             slot->id == brush_book.factory.front().id)) {
        message(tr("shelf.locked"));
        return;
    }
    auto id = slot->id;
    auto type = slot->tool;
    auto active = options.tool == type && keys.current(type) == id;
    const bool material = slot->owns_tip();
    if (!keys.remove_subtool(id)) {
        message(tr("studioTools.inUse"));
        return;
    }
    if (material) {
        if (brush_book.initial(id))
            keys.removed_defaults.insert(id);
        std::erase_if(brush_book.edited, [&](auto& entry) { return entry.id == id; });
        brush_book.dirty = !brush_book.path.empty();
        brush_book.save();
    }
    shelf_samples.erase(id);
    auto& prefs = preferences_.liquid;
    std::erase(prefs.presets, id);
    for (auto& [_, v] : prefs.child_order)
        std::erase(v, item.key());
    std::erase_if(liquid.last_member, [&](auto& pair) { return pair.second.slot == id; });
    if (auto next = keys.current(type); !next.empty())
        keys.project(next, options);
    if (active) {
        if (!keys.current(type).empty() && tool_choice(type))
            select_tool(type);
        else {
            options.tool = drawing_tool();
            resolve_tool();
        }
    }
    if (!opts.settings.empty() && !settings_error)
        preferences_.save(opts.settings);
    queue_input_settings();
    panels.changed = rebuild = true;
}

void App::subtool_panel(Box bounds) {
    const auto view = panels.building;
    auto& state = panels.layout.panels.at(view);
    const auto& category = shelf_family(state);
    const bool drawing = drawing_class(category);
    const float w = bounds.w, h = bounds.h;
    if (w < 100 || h < 86)
        return;
    struct Tab {
        ShelfBox box;
        std::string title, key;
        std::vector<OrbTool> rows;
    };
    std::vector<Tab> tabs;
    auto add_family = [&](const OrbGroup& family) {
        for (auto& row : orb_choices(family, true)) {
            auto* slot = keys.slot(row.slot);
            const auto owner = slot ? slot->shelf() : row.tool;
            auto name = slot ? slot->shelf_group : std::string{};
            // One tab per visible toolbox within a class. An imported CSP
            // brush can share a tab with a native pen without changing engine.
            const auto title = name.empty() ? box_title(owner) : name;
            const auto key = toolbox_id(owner, name);
            auto found = std::ranges::find(tabs, key, &Tab::key);
            if (found == tabs.end()) {
                tabs.push_back({{owner, name}, title, key, {}});
                found = std::prev(tabs.end());
            }
            found->rows.push_back(std::move(row));
        }
    };
    if (drawing) {
        add_family(orb_group(Tool::Pen));
        add_family(orb_group(Tool::Brush));
    } else
        add_family(category);
    if (tabs.empty())
        tabs.push_back({{category.tools.front(), {}}, category.label(), category.tag, {}});
    auto active = OrbTool{options.tool, std::string(keys.current(options.tool)), {}}.key();
    const bool follow = state.shelf_seen != active;
    state.shelf_seen = active;
    auto tab = std::ranges::find_if(tabs, [&](const auto& t) {
        return std::ranges::find(t.rows, follow ? active : state.shelf_item, &OrbTool::key) != t.rows.end();
    });
    if (tab == tabs.end())
        tab = std::ranges::find(tabs, state.shown_box, &Tab::key);
    if (tab == tabs.end())
        tab = tabs.begin();
    const bool changed = state.shown_box != tab->key || follow;
    if (state.shown_box != tab->key) {
        state.shown_box = tab->key;
        finish_edit(state);
        state.scroll = 0;
    }
    auto& rows = tab->rows;
    if (follow && std::ranges::find(rows, active, &OrbTool::key) != rows.end())
        state.shelf_item = active;
    auto chosen = std::ranges::find(rows, state.shelf_item, &OrbTool::key);
    if (chosen == rows.end() && !rows.empty()) {
        chosen = rows.begin();
        state.shelf_item = chosen->key();
    }
    const auto item = chosen == rows.end() ? OrbTool{tab->box.owner, {}, tab->title} : *chosen;
    const auto& family = chosen == rows.end() ? category : tool_family(item.tool, item.slot);
    if (chosen != rows.end())
        state.shelf_last[tab->key] = item.key();
    if (state.shelf_pending != item.key())
        finish_edit(state);
    auto tag = family.tag;
    const bool pinned = !state.toolbox.empty();
    const bool full = w >= 158;
    if (full && (h >= 139 || tabs.size() == 1)) {
        Widget header{groupChoice, PanelScroll, Kind::Button, {5, 3, w - 98, 29}};
        header.plain = true;
        header.tip = header.accessible_name = drawing ? tr("brush.unified") : category.label();
        header.paint = [this, title = header.tip](auto& p, Box r) {
            auto color = ui::palette(scene().theme()).ink;
            glyph(p, {r.x, r.y, 14, r.h}, Drag, color, 12);
            p.text({r.x + 17, r.y, r.w - 18, r.h}, title, color, 12);
        };
        toolbox_handle(header, tab->box);
        put(std::move(header));
    } else {
        // Keep the current toolbox draggable when only a selector fits.
        Widget handle{groupChoice, PanelScroll, Kind::Button, {4, 3, 25, 29}};
        handle.plain = true;
        handle.tip = handle.accessible_name = tab->title;
        handle.paint = [this](auto& p, Box r) { glyph(p, r, Drag, ui::palette(scene().theme()).ink, 15); };
        toolbox_handle(handle, tab->box);
        put(std::move(handle));
    }
    button(
        26706, PanelScroll, {full ? w - 88 : 31.f, 3, full ? 48.f : std::min(48.f, w - 68), 29}, "CSP",
        [this, tag, drawing] { open_local_tools(drawing ? "pen" : tag); }, false,
        brush_book.ready && !brush_book.importer_busy() && !brush_book.protected_file && !input_error,
        tr("shelf.local"));
    icon(
        groupPin, PanelScroll, {w - 36, 3, 31, 29}, Pin, tr(pinned ? "shelf.follow" : "shelf.pin"),
        [this, view, tag, pinned] {
            auto& panel = panels.layout.panels.at(view);
            panel.toolbox = pinned ? std::string{} : tag;
            panel.shelf_seen.clear();
            panels.changed = rebuild = true;
        },
        pinned, true, 16);
    auto target = [this, view](Id local, const ShelfBox& box, std::size_t gap = end_of_list) {
        auto id = *panels.control(view, local);
        shelf_targets[id] = {id, &palette_group(keys.parent_of(box.owner, box.name), box.owner), gap, false, box};
    };
    float top = 36;
    if (tabs.size() > 1) {
        auto choose = [this, view](const OrbTool& member) {
            auto& v = panels.layout.panels.at(view);
            finish_edit(v);
            v.shelf_item = member.key();
            if (tool_choice(member.tool, member.slot))
                choose_tool(member.tool, member.slot);
            else
                message(tr("toolIO.inactive"));
            rebuild = true;
        };
        auto preferred = [&](const Tab& t) {
            auto usable = [this](const auto& row) { return bool(tool_choice(row.tool, row.slot)); };
            if (auto last = state.shelf_last.find(t.key); last != state.shelf_last.end()) {
                auto it = std::ranges::find(t.rows, last->second, &OrbTool::key);
                if (it != t.rows.end() && usable(*it))
                    return *it;
            }
            for (const auto& row : t.rows)
                if (row.slot == keys.current(row.tool) && usable(row))
                    return row;
            auto first = std::ranges::find_if(t.rows, usable);
            return first != t.rows.end() ? *first : t.rows.front();
        };
        auto columns = std::clamp<std::size_t>(std::size_t((w - 8) / 89), 1, tabs.size());
        auto lines = (tabs.size() + columns - 1) / columns;
        if (lines * 31 > std::min(124.f, h - 128)) {
            std::vector<std::string> titles;
            std::vector<OrbTool> members;
            for (const auto& t : tabs) {
                titles.push_back(t.title);
                members.push_back(preferred(t));
            }
            const bool inline_tab = h < 139 && full;
            dropdown(
                shelfTabs, PanelScroll, {inline_tab ? 32.f : 5.f, inline_tab ? 3.f : top, inline_tab ? w - 124 : w - 10, 29},
                std::move(titles), tab - tabs.begin(),
                [choose, members = std::move(members)](std::size_t i) { choose(members.at(i)); }, true);
            if (!inline_tab)
                top += 32;
        } else {
            const float dx = (w - 8) / columns;
            for (std::size_t i = 0; i < tabs.size(); ++i) {
                auto& t = tabs[i];
                auto id = i < shelfActions - shelfTabs ? shelfTabs + i : dynamic_id++;
                const bool selected = &t == &*tab;
                Widget control{
                    id, PanelScroll, Kind::Button, {4 + (i % columns) * dx, top + (i / columns) * 31, dx - 2, 29}};
                control.selected = selected;
                control.radius = 4;
                control.tip = control.accessible_name = t.title;
                control.paint = [this, name = t.title, icon = symbol(t.box.owner), selected,
                                 style = mark_for(keys, t.key)](auto& p, Box r) {
                    auto c = ui::palette(scene().theme());
                    auto ink = selected ? c.on_accent : c.ink;
                    tool_mark(p, {r.x + 3, r.y, 22, r.h}, style, icon, ink, 16);
                    p.text({r.x + 26, r.y, r.w - 29, r.h}, name, ink, 12);
                };
                control.on_event = [choose, member = preferred(t)](auto&, Id, const ui::Event& e) {
                    if (e.type == ui::Input::Action)
                        choose(member);
                };
                toolbox_handle(control, t.box);
                put(std::move(control));
                target(id, t.box);
            }
            top += lines * 31 + 2;
        }
    }
    const auto y_bottom = h - 39;
    const auto height = std::max(8.f, y_bottom - top - 3);
    put({pane, PanelScroll, Kind::Group, {4, top, w - 8, height}});
    target(pane, tab->box);
    auto hint = shelf_drag_hint(keys);
    float y = 0;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        const auto* slot = keys.slot(row.slot);
        const bool enabled = slot ? slot->selectable() : bool(tool_choice(row.tool));
        const bool selected = state.shelf_item == row.key();
        const bool is_active = active == row.key();
        const bool sample = (slot && ((slot->owns_tip() && slot->options.ink_style && slot->target() == Tool::Ink) ||
                                      slot->options.process.outline)) ||
                            (drawing && (row.tool == Tool::Pen || row.tool == Tool::Pencil || row.tool == Tool::Brush));
        const float pitch = state.compact ? 33.f : sample ? 65.f : 43.f;
        auto local = dynamic_id++;
        auto title = row.title;
        for (const auto& key : keys.tools)
            if (!row.slot.empty() && key.subtool == row.slot && key.key) {
                title += "   " + keys.describe(key.key, key.modifiers);
                break;
            }
        Widget button{local, pane, Kind::Button, {1, y, w - 19, pitch - 2}};
        button.plain = true;
        button.context_menu = true;
        button.selected = selected;
        button.accessible_name = title;
        button.tip = title + "  ·  " + (enabled ? hint : tr("toolIO.inactive"));
        button.paint = [this, row, local, enabled, selected, is_active, sample, title](auto& p, Box b) {
            auto c = ui::palette(scene().theme());
            auto ink = selected ? c.on_accent : enabled ? c.ink : c.secondary;
            const auto* entry = keys.slot(row.slot);
            if (is_active)
                p.box({b.x, b.y + 6, 3, b.h - 12}, selected ? ink : c.accent, 1);
            float top = b.y;
            if (sample && b.h > 50) {
                auto area = Box{b.x + 3, b.y + 1, b.w - 6, b.h - 22};
                if (entry && (entry->options.ink_style || entry->options.process.outline) &&
                    (entry->target() == Tool::Ink || entry->options.process.outline)) {
                    if (auto picture = shelf_picture(*entry))
                        p.transformed_image(area, picture, {}, ink);
                    else
                        p.text(area, tr("brush.loading"), ink, 11, ui::Align::Center);
                } else {
                    const auto& o = entry ? entry->options : options;
                    const bool variable = row.tool == Tool::Pen ? o.pen.pressure : o.brush.pressure_on;
                    const float width = row.tool == Tool::Pen     ? o.pen.width_px
                                        : row.tool == Tool::Brush ? o.brush.width_px
                                                                  : 1;
                    auto previous = ui::Point{area.x + 7, area.y + area.h * .5f};
                    for (int j = 1; j <= 56; ++j) {
                        const auto t = j / 56.f;
                        auto point = ui::Point{area.x + 7 + t * (area.w - 14),
                                               area.y + area.h * (.5f + .25f * std::sin(t * 6.2831853f))};
                        const float pressure = variable ? std::max(.1f, std::sin(t * 3.1415927f)) : 1.f;
                        p.line(previous, point, ink, std::clamp(width * .65f, 1.f, 13.f) * pressure);
                        previous = point;
                    }
                }
                top += b.h - 22;
                const auto style = mark_for(keys, row.key());
                if (style.icon || style.background)
                    tool_mark(p, {b.x + 5, top, 20, 20}, style, symbol(row.tool), ink, 14);
                p.text({b.x + 27, top, b.w - 53, 21}, row.title, ink, 12, ui::Align::Right);
                glyph(p, {b.x + b.w - 21, top, 20, 21}, Drag, ink, 12);
                if (!selected)
                    p.box({b.x + 2, b.y + b.h - 1, b.w - 4, 1}, c.edge);
            } else {
                auto line = Box{b.x + 4, top, 24, b.y + b.h - top};
                tool_mark(p, line, mark_for(keys, row.key()), symbol(entry ? entry->target() : row.tool), ink, 15);
                p.text({b.x + 31, top, b.w - 54, line.h}, title, ink, 12, ui::Align::Left);
                glyph(p, {b.x + b.w - 21, b.y, 20, b.h}, Drag, ink, 13);
            }
            if (shelf_hover.target == local)
                p.box({b.x + 2, shelf_hover.below ? b.y + b.h - 2 : b.y, b.w - 4, 2}, c.accent, 1);
        };
        struct Press {
            std::optional<ui::Point> down;
            bool moved{};
        };
        button.on_event = [this, view, row, enabled, press = std::make_shared<Press>()](ui::Scene& s, Id id,
                                                                                        const ui::Event& e) {
            using enum ui::Input;
            auto& [down, moved] = *press;
            if (e.type == Context) {
                auto* preset = keys.slot(row.slot);
                tool_symbol_menu(id, e.position, row.key(), preset ? preset->target() : row.tool);
                return;
            }
            if (e.type == Down) {
                auto rect = s.bounds(id);
                bool grip = e.position.x >= rect.x + rect.w - 31;
                moved = false;
                down.reset();
                if ((e.device != ui::Device::Touch || grip) && (e.device != ui::Device::Mouse || e.button == 1)) {
                    down = e.position;
                    if (grip)
                        s.claim_drag();
                }
                return;
            }
            if (e.type == Action) {
                if (std::exchange(moved, false))
                    return;
                auto& state = panels.layout.panels.at(view);
                finish_edit(state);
                state.shelf_item = row.key();
                if (enabled) {
                    choose_tool(row.tool, row.slot);
                    if (popup_view == view)
                        close_popup_panel();
                } else
                    message(tr("toolIO.inactive"));
                rebuild = true;
                return;
            }
            if (!down || (e.type != Move && e.type != Up && e.type != Cancel))
                return;
            auto prior = shelf_hover;
            shelf_hover = {};
            if (e.type != Cancel &&
                (moved || std::hypot(e.position.x - down->x, e.position.y - down->y) > ui::drag_threshold(e.device))) {
                moved = true;
                s.claim_drag();
                auto [surface, point] = drop_position(e);
                const auto hit = s.hit(point, surface);
                if (auto target = shelf_targets.find(hit); target != shelf_targets.end()) {
                    shelf_hover = target->second;
                    if (shelf_hover.gap != end_of_list) {
                        auto box = s.bounds(hit);
                        if (point.y > box.y + box.h / 2) {
                            ++shelf_hover.gap;
                            shelf_hover.below = true;
                        }
                    }
                } else if (auto group = class_targets.find(hit);
                           group != class_targets.end() && keys.custom_classes.contains(group->second)) {
                    if (auto member = palette_choice(group->second)) {
                        const auto* slot = keys.slot(member->slot);
                        const auto box = slot ? ShelfBox{slot->shelf(), slot->shelf_group} : ShelfBox{member->tool, {}};
                        shelf_hover = {hit, &palette_group(group->second, box.owner), end_of_list, false, box};
                    }
                } else {
                    for (auto& [v, panel] : panels.layout.panels) {
                        if (panel.kind != Panel::Tools)
                            continue;
                        for (unsigned k = 0; k <= unsigned(Tool::Last); ++k) {
                            auto id = panels.control(v, ToolStart + k);
                            if (id && s.contains(*id) && s.surface_of(*id) == surface &&
                                (*id == hit || (!hit && s.bounds(*id).contains(point)))) {
                                shelf_hover = {*id, &orb_group(Tool(k)), end_of_list, false, ShelfBox{Tool(k), {}}};
                                break;
                            }
                        }
                        if (shelf_hover.group)
                            break;
                    }
                }
            }
            if (prior != shelf_hover || e.type != Move) {
                if (prior.target && s.contains(prior.target))
                    s.invalidate(prior.target);
                if (shelf_hover.target)
                    s.invalidate(shelf_hover.target);
            }
            if (e.type != Move) {
                down.reset();
                auto next = std::exchange(shelf_hover, {});
                if (next.group && e.type == Up) {
                    bool copy =
                        keys.clone_mask && (surface_modifiers(e.modifiers) & keys.clone_mask) == keys.clone_mask;
                    shelf_drop(row, *next.group, next.gap, copy, next.box);
                }
            }
        };
        put(std::move(button));
        const ShelfBox landing = slot ? ShelfBox{slot->shelf(), slot->shelf_group} : ShelfBox{row.tool, {}};
        target(local, landing, row.ordinal - 1);
        if (changed && selected) {
            if (y < state.scroll)
                state.scroll = y;
            else if (y + pitch > state.scroll + height)
                state.scroll = std::max(0.f, y + pitch - height);
        }
        y += pitch;
    }
    if (rows.empty())
        label(26710, pane, {6, 2, w - 21, 48}, tr("shelf.empty"), 12);
    scroll_panel(pane, y + 1, 38);
    auto apply = [this, view, item] {
        auto& v = panels.layout.panels.at(view);
        if (v.shelf_remove)
            remove_shelf_item(item);
        else {
            if (v.shelf_text.find_first_not_of(" \t\r\n") == std::string::npos) {
                message(tr("shelf.name"));
                return;
            }
            rename_shelf_item(item, v.shelf_text, v.shelf_new);
        }
        // Opening a manager may have closed the mobile popover.
        if (auto found = panels.layout.panels.find(view); found != panels.layout.panels.end())
            finish_edit(found->second);
        rebuild = true;
    };
    if (state.shelf_edit) {
        if (state.shelf_remove)
            label(shelfEdit, PanelScroll, {6, y_bottom, w - 82, 34}, tr("shelf.removePrompt"), 12);
        else {
            Widget edit{shelfEdit, PanelScroll, Kind::TextField, {5, y_bottom, w - 83, 33}, 0, state.shelf_text};
            edit.accessible_name = tr("studioTools.name");
            edit.on_event = [this, view, apply](auto& s, Id id, const auto& e) {
                if (e.type == ui::Input::Change)
                    panels.layout.panels.at(view).shelf_text = s.get(id).text;
                else if (e.type == ui::Input::Action)
                    apply();
            };
            put(std::move(edit));
        }
        icon(shelfApply, PanelScroll, {w - 74, y_bottom, 33, 33}, Check, tr("shelf.apply"), apply, true);
        icon(shelfCancel, PanelScroll, {w - 38, y_bottom, 33, 33}, Close, tr("dialogs.cancel"), [this, view] {
            finish_edit(panels.layout.panels.at(view));
            rebuild = true;
        });
        return;
    }
    auto edit = [this, item, view](bool create, bool remove) {
        auto& v = panels.layout.panels.at(view);
        v.shelf_item = v.shelf_pending = item.key();
        v.shelf_edit = true;
        v.shelf_new = create;
        v.shelf_remove = remove;
        v.shelf_text = create ? std::string{} : item.title;
        rebuild = true;
    };
    constexpr std::size_t actions = 7;
    auto width = (w - 10) / actions;
    auto action = [&](unsigned col, Glyph symbol, const char* text, auto fn, bool enabled = true) {
        icon(shelfActions + col, PanelScroll, {5 + width * col, y_bottom, width - 1, 33}, symbol, tr(text),
             std::move(fn), false, enabled, 16);
    };
    action(0, Add, "shelf.new", [edit] { edit(true, false); }, !input_error);
    action(
        1, Duplicate, "shelf.duplicate",
        [this, item, tag] { shelf_drop(item, palette_group(tag, item.tool), end_of_list, true); },
        !rows.empty() && !input_error);
    action(
        2, ImportIn, "shelf.import", [this, box = tab->box] { import_brushes(box); }, brush_book.ready && !input_error);
    action(3, Pencil, "shelf.rename", [edit] { edit(false, false); }, !rows.empty() && !input_error);
    action(
        4, Wrench, "shelf.details",
        [this, item] {
            if (tool_choice(item.tool, item.slot)) {
                choose_tool(item.tool, item.slot);
                open_shelf(true);
            } else
                open_slot_editor(item);
        },
        !rows.empty());
    action(5, Remove, "shelf.remove", [edit] { edit(false, true); }, !item.slot.empty() && !input_error);
    action(
        6, ExportOut, "shelf.export", [this, item] { export_subtool(item); },
        !rows.empty() && !dialog && !brush_book.exporting.valid() &&
            (keys.slot(item.slot) || native_output(item.tool)));
}
}  // namespace retas::studio
