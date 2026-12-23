#include "config_comparison.hpp"
#include "rgb_hex.hpp"
#include <algorithm>

namespace retas::studio::config {
namespace {
using Area = SettingsArea;
std::string group_title(const std::string& tag) {
    auto& group = orb_group(tag, Tool::Pen);
    return group.tag == tag ? tr(group.title) : tag;
}
std::string member_title(const InputProfile& profile, std::string id) {
    if (id.starts_with("preset/"))
        id.erase(0, 7);
    else if (id.starts_with("tool/"))
        id.erase(0, 5);
    if (toolbox_owner(id))
        return toolbox_title(id);
    if (auto item = profile.custom_classes.find(id); item != profile.custom_classes.end())
        return item->second;
    if (auto* slot = profile.slot(id))
        return display_title(slot->title);
    if (auto tool = native_tool(id))
        return tool_name(*tool);
    return id.empty() ? tr("backup.absent") : id;
}
std::string sequence(const Values& state, const Json& ids, bool groups = false) {
    std::string text;
    for (const auto& item : ids) {
        auto id = item.get<std::string>();
        if (!text.empty())
            text += "  ›  ";
        text += groups ? group_title(id) : member_title(state.keys, id);
    }
    return text.empty() ? tr("backup.original_order") : text;
}
Json slot_order(const InputProfile& profile) {
    Json order = Json::array();
    for (const auto& slot : profile.subtools)
        order.push_back(slot.id);
    return order;
}
}  // namespace
void order_slots(InputProfile& dest, const InputProfile& source) {
    std::map<std::string, std::size_t> indices;
    for (const auto& slot : source.subtools)
        indices.emplace(slot.id, indices.size());
    // Keep unselected, locally added tools in their relative order.
    std::stable_sort(dest.subtools.begin(), dest.subtools.end(), [&](const auto& a, const auto& b) {
        auto index = [&](const auto& slot) {
            const auto it = indices.find(slot.id);
            return it == indices.end() ? indices.size() : it->second;
        };
        return index(a) < index(b);
    });
}
namespace {
auto cycle_order(const InputProfile& profile) {
    std::map<Chord, std::vector<std::string>> order;
    for (const auto& binding : profile.tools)
        if (binding.key)
            order[{binding.key, binding.modifiers, binding.scope}].push_back(
                binding.subtool.empty() ? "tool/" + binding.name : "preset/" + binding.subtool);
    return order;
}
void order_bindings(InputProfile& dest, const InputProfile& source, const Chord& chord) {
    auto matches = [&](const Binding& b) {
        return b.key == chord.key && b.modifiers == chord.mods && b.scope == chord.scope;
    };
    std::vector<Binding> sorted;
    for (const auto& b : source.tools)
        if (matches(b) && std::ranges::find(dest.tools, b) != dest.tools.end())
            sorted.push_back(b);
    auto it = sorted.begin();
    for (auto& b : dest.tools)
        if (it != sorted.end() && matches(b) && std::ranges::find(sorted, b) != sorted.end())
            b = *it++;
}
}  // namespace

void Comparison::tool_groups() {
    tool_preferences();
    const auto section = tr("backup.tool_groups");
    const auto& a = left.preferences.at("liquid");
    const auto& b = right.preferences.at("liquid");
    for (auto [field, title] : {std::pair{"groupOrder", "backup.group_order"},
                                {"subtools", "liquid.mode_select"},
                                {"tools", "liquid.tools"},
                                {"presets", "liquid.presets"}}) {
        auto describe = [&](const Values& state, const Json& value) {
            if (value.is_boolean())
                return tr(value.get<bool>() ? "liquid.presets" : "liquid.tools");
            return sequence(state, value, std::string_view(field) == "groupOrder");
        };
        add({Area::Compact, Kind::Tools, section, tr(title), describe(left, a.at(field)), describe(right, b.at(field)),
             a.at(field) != b.at(field)},
            {[field](Values& dest, const Values& src) {
                dest.preferences["liquid"][field] = src.preferences.at("liquid").at(field);
            }});
    }
    std::set<std::string> groups;
    for (auto* liquid : {&a, &b})
        for (const auto& [tag, _] : liquid->at("childOrder").items())
            groups.insert(tag);
    for (const auto& group : groups) {
        const auto l = a.at("childOrder").value(group, Json(nullptr));
        const auto r = b.at("childOrder").value(group, Json(nullptr));
        add({Area::Compact, Kind::Tools, group_title(group), tr("backup.tool_order"), sequence(left, l),
             sequence(right, r), l != r},
            {[group](Values& dest, const Values& src) {
                const auto& from = src.preferences.at("liquid").at("childOrder");
                auto& to = dest.preferences["liquid"]["childOrder"];
                if (from.contains(group))
                    to[group] = from.at(group);
                else
                    to.erase(group);
            }});
    }
    // Parent links and class declarations form a single restore choice:
    // applying one without the other could strand an entire toolbox.
    const auto& lhs = left.keys;
    const auto& rhs = right.keys;
    auto describe_tree = [&](const InputProfile& p) {
        std::string text;
        for (const auto& [box, tag] : p.box_parent) {
            if (!text.empty())
                text += "  ·  ";
            text += (p.custom_classes.contains(tag) ? p.custom_classes.at(tag) : group_title(tag));
            text += "  ›  " + toolbox_title(box);
        }
        return text.empty() ? tr("backup.original_order") : text;
    };
    if (lhs.box_parent != rhs.box_parent || lhs.custom_classes != rhs.custom_classes)
        add({Area::Input, Kind::Tools, section, tr("backup.toolboxTree"), describe_tree(lhs), describe_tree(rhs), true},
            {[](Values& dest, const Values& src) {
                dest.keys.custom_classes = src.keys.custom_classes;
                dest.keys.box_parent = src.keys.box_parent;
            }});
    std::set<std::string> marks;
    for (auto* p : {&lhs, &rhs})
        for (const auto& [key, value] : p->tool_symbols)
            marks.insert(key);
    for (const auto& key : marks) {
        auto mark = [&](const InputProfile& p) {
            auto it = p.tool_symbols.find(key);
            return it == p.tool_symbols.end() ? ToolSymbol{} : it->second;
        };
        const auto l = mark(lhs), r = mark(rhs);
        if (l == r)
            continue;
        auto label = [](const ToolSymbol& m) {
            auto text = m.icon ? tool_name(*m.icon) : tr("backup.absent");
            if (m.background)
                text += "  " + rgb_hex::hex(*m.background);
            return text;
        };
        add({Area::Input, Kind::Tools, tr("shelf.iconShape"),
             member_title(lhs.tool_symbols.contains(key) ? lhs : rhs, key), label(l), label(r), true},
            {[key](Values& dest, const Values& src) {
                auto it = src.keys.tool_symbols.find(key);
                if (it == src.keys.tool_symbols.end())
                    dest.keys.tool_symbols.erase(key);
                else
                    dest.keys.tool_symbols[key] = it->second;
            }});
    }
    std::set<std::string> choices;
    for (auto* p : {&lhs, &rhs})
        for (const auto& [key, value] : p->last_choice)
            choices.insert(key);
    for (const auto& key : choices) {
        const auto from = lhs.last_choice.contains(key) ? lhs.last_choice.at(key) : std::string{};
        const auto to = rhs.last_choice.contains(key) ? rhs.last_choice.at(key) : std::string{};
        if (from == to)
            continue;
        add({Area::Input, Kind::Tools, tr("backup.active_tool"), member_title(from.empty() ? rhs : lhs, key),
             member_title(lhs, from), member_title(rhs, to), true},
            {[key](Values& dest, const Values& src) {
                if (src.keys.last_choice.contains(key))
                    dest.keys.last_choice[key] = src.keys.last_choice.at(key);
                else
                    dest.keys.last_choice.erase(key);
            }});
    }
    // Registration order is the fallback when no explicit palette order exists.
    auto l = slot_order(left.keys), r = slot_order(right.keys);
    if (l != r) {
        // Skip the common prefix so a change at the end of a large library
        // is visible in the first line of the comparison.
        std::size_t first = 0;
        while (first < std::min(l.size(), r.size()) && l[first] == r[first])
            ++first;
        auto changed = [&](const Values& state, const Json& ids) {
            if (first == ids.size())
                return tr("backup.absent");
            auto names = Json(ids.begin() + first, ids.end());
            return std::to_string(first + 1) + ".  " + sequence(state, names);
        };
        add({Area::Input, Kind::Tools, section, tr("backup.registration_order"), changed(left, l), changed(right, r),
             true},
            {[](Values& dest, const Values& src) { order_slots(dest.keys, src.keys); }});
    }
    std::set<Tool> families;
    for (const auto* p : {&left.keys, &right.keys})
        for (const auto& [tool, _] : p->selected)
            families.insert(tool);
    for (auto tool : families) {
        auto from = std::string(left.keys.current(tool)), to = std::string(right.keys.current(tool));
        add({Area::Input, Kind::Tools, tool_name(tool), tr("backup.active_tool"), member_title(left.keys, from),
             member_title(right.keys, to), from != to},
            {[tool](Values& dest, const Values& src) {
                auto id = src.keys.current(tool);
                if (id.empty())
                    dest.keys.selected.erase(tool);
                else if (auto* item = dest.keys.slot(id); item && item->tool == tool)
                    dest.keys.selected[tool] = id;
                else
                    throw std::invalid_argument("backup.dependency");
            }});
    }
    auto omitted = left.keys.removed_defaults;
    omitted.insert(right.keys.removed_defaults.begin(), right.keys.removed_defaults.end());
    for (const auto& id : omitted) {
        if (left.keys.slot(id) || right.keys.slot(id))
            continue;  // The slot itself owns its removal or reinstatement.
        const bool absent = left.keys.removed_defaults.contains(id);
        if (absent == right.keys.removed_defaults.contains(id))
            continue;
        auto name = recipe(id) ? display_title(recipe(id)->title) : id;
        add({Area::Input, Kind::Tools, tr("backup.default_tool"), name, tr(absent ? "backup.absent" : "dialogs.on"),
             tr(absent ? "dialogs.on" : "backup.absent"), true},
            {[id](Values& dest, const Values& src) {
                if (src.keys.removed_defaults.contains(id))
                    dest.keys.removed_defaults.insert(id);
                else
                    dest.keys.removed_defaults.erase(id);
            }});
    }
    const auto before = cycle_order(left.keys);
    auto after = cycle_order(right.keys);
    for (const auto& [chord, members] : before) {
        auto& current = after[chord];
        if (members.size() < 2 || members == current)
            continue;
        add({Area::Input, Kind::Tools, tr("backup.binding_order"), left.keys.describe(chord.key, chord.mods),
             sequence(left, members), sequence(right, current), true},
            {[chord](Values& dest, const Values& src) { order_bindings(dest.keys, src.keys, chord); }});
    }
}

void commit_tool_draft(App& app, const InputProfile& next, const StrokeOptions& tools, bool persist) {
    const auto& edit = *app.key_editor;
    auto prefs = app.preferences_;
    const bool palette = edit.restored_groups && edit.restored_groups->liquid.groups() != prefs.liquid.groups();
    const bool properties = edit.restored_groups && !prefs.same_tool_options(*edit.restored_groups);
    if (palette)
        prefs.liquid.groups() = edit.restored_groups->liquid.groups();
    if (properties)
        prefs.restore(Area::ToolOptions, *edit.restored_groups);
    if (!persist) {
        if (palette) {
            prefs.protect(Area::Compact, app.preferences_);
            app.temporary_settings.insert(Area::Compact);
        }
        if (properties) {
            prefs.protect(Area::ToolOptions, app.preferences_);
            app.temporary_settings.insert(Area::ToolOptions);
        }
        if (next.encoded(tools) != app.keys.encoded(app.options)) {
            if (!app.temporary_input)
                app.temporary_input.emplace(App::TemporaryInput{app.keys});
            auto& temp = *app.temporary_input;
            temp.groups = true;
            temp.slots.insert(edit.edited_slots.begin(), edit.edited_slots.end());
            for (const auto& s : next.subtools)
                if (s.owns_tip() && !temp.before.slot(s.id))
                    temp.brushes.insert(s.id);
            app.temporary_settings.insert(Area::Input);
        }
        for (const auto& s : next.subtools) {
            auto* old = app.keys.slot(s.id);
            if (s.owns_tip() && old && old->options.ink_style &&
                (s.title != old->title || s.options.ink_style != old->options.ink_style)) {
                app.temporary_brushes.try_emplace(s.id, old->as_preset());
                app.temporary_settings.insert(Area::Brush);
            }
        }
    } else {
        if (app.opts.settings.empty() || app.settings_error)
            throw std::runtime_error("settings.read_only");
        auto previous = app.persistent_input(app.keys);
        auto before = app.options;
        for (const auto& [_, id] : previous.selected)
            previous.project(id, before);
        auto stored = next;
        auto pending_brushes = app.temporary_brushes;
        std::erase_if(pending_brushes, [&](const auto& entry) {
            return edit.edited_slots.contains(entry.first) || !stored.slot(entry.first);
        });
        for (const auto& [id, preset] : pending_brushes) {
            auto* slot = stored.edit_slot(id);
            slot->title = preset.title;
            slot->options.ink_style = preset.style;
        }
        if (palette && prefs.held.contains(Area::Compact)) {
            // Preserve any unrelated session-only gestures in the compact settings.
            auto saved = *prefs.held.at(Area::Compact);
            saved.liquid.groups() = prefs.liquid.groups();
            prefs.held.erase(Area::Compact);
            if (!prefs.same_compact(saved))
                prefs.protect(Area::Compact, saved);
        }
        if (properties)
            prefs.held.erase(Area::ToolOptions);
        app.publish_input(stored, tools);
        bool wrote_prefs = false;
        try {
            if (palette || properties) {
                prefs.save(app.opts.settings);
                wrote_prefs = true;
            }
            store_brushes(app, stored, previous);
        } catch (...) {
            app.publish_input(previous, before);
            if (wrote_prefs)
                app.preferences_.save(app.opts.settings);
            throw;
        }
        app.temporary_brushes = std::move(pending_brushes);
        if (app.temporary_brushes.empty())
            app.temporary_settings.erase(Area::Brush);
        if (palette && !prefs.held.contains(Area::Compact))
            app.temporary_settings.erase(Area::Compact);
        if (properties)
            app.temporary_settings.erase(Area::ToolOptions);
        app.temporary_input.reset();
        app.temporary_settings.erase(Area::Input);
        app.input_error = false;
    }
    app.preferences_ = std::move(prefs);
    app.liquid.last_member.clear();
}
}  // namespace retas::studio::config
