#include "config_comparison.hpp"
#include <algorithm>
#include <tuple>

namespace retas::studio::config {
namespace {
using Area = SettingsArea;
using Owners = std::map<Chord, std::set<Target>>;
using Bindings = std::map<Target, std::vector<Binding>>;
Bindings bindings(const InputProfile& profile) {
    Bindings result;
    for (bool tool : {false, true})
        for (const auto& b : tool ? profile.tools : profile.menu) {
            auto& entries = result[{tool, b.name, b.scope, b.subtool}];
            if (b.key && std::ranges::find(entries, b) == entries.end())
                entries.push_back(b);
        }
    return result;
}
Owners owners(const InputProfile& profile) {
    Owners result;
    for (bool tool : {false, true})
        for (const auto& b : tool ? profile.tools : profile.menu)
            if (b.key)
                result[{b.key, b.modifiers, b.scope}].insert({tool, b.name, b.scope, b.subtool});
    return result;
}
void replace_binding(const Target& id, InputProfile& to, const InputProfile& from) {
    auto& dest = id.tool ? to.tools : to.menu;
    const auto& src = id.tool ? from.tools : from.menu;
    auto member = [&](const auto& b) { return id.matches(b); };
    const auto first = std::ranges::find_if(dest, member) - dest.begin();
    std::erase_if(dest, member);
    std::vector<Binding> replacement;
    std::ranges::copy_if(src, std::back_inserter(replacement), member);
    if (replacement.empty() && id.subtool.empty() && !id.name.starts_with("AUTO_"))
        replacement.push_back({id.name, 0, 0, id.scope});
    dest.insert(dest.begin() + first, replacement.begin(), replacement.end());
}
std::string key_label(const InputProfile& p, const std::vector<Binding>& list) {
    std::string result;
    for (auto& b : list) {
        if (!result.empty())
            result += "  /  ";
        result += p.describe(b.key, b.modifiers);
    }
    return result.empty() ? tr("input.unassigned") : result;
}
std::string toggle(bool value) {
    return tr(value ? "dialogs.on" : "dialogs.off");
}
std::string action_label(const InputProfile& profile, const AutoAction* action) {
    if (!action)
        return tr("backup.absent");
    auto text = display_title(action->title);
    for (const auto& step : action->steps) {
        auto b = step.starts_with("BRUSH/")  ? Binding{"", 0, 0, {}, step.substr(6)}
                 : step.starts_with("TOOL/") ? Binding{step.substr(5)}
                                             : Binding{step};
        text += "  ›  " + command_title(profile, b);
    }
    return text;
}
using RuleKey = std::tuple<unsigned, unsigned, unsigned, std::string>;
auto indexed_rules(const InputProfile& p) {
    std::map<RuleKey, const ModifierRule*> result;
    for (const auto& r : p.rules)
        result[{r.tool, r.layer, r.mask, r.subtool}] = &r;
    return result;
}
void compare_rules(Comparison& d, bool tools_only, bool with_groups) {
    const auto& a = d.left.keys;
    const auto& b = d.right.keys;
    auto x = indexed_rules(a), y = indexed_rules(b);
    for (auto& [id, _] : y)
        x.try_emplace(id, nullptr);
    for (auto& [id, l] : x) {
        auto r = y[id];
        const auto& rule = l ? *l : *r;
        if (tools_only && !rule.tool)
            continue;
        auto available = [&](const auto& slot) {
            return slot.empty() || b.slot(slot) || (with_groups && a.slot(slot));
        };
        const bool known =
            !l || ((!l->tool || native_tool(l->tool)) && (l->action <= SelectToggle || native_tool(l->action)) &&
                   available(l->subtool) && available(l->target));
        Row row{Area::Input,
                tools_only ? Kind::Tools : Kind::Modifiers,
                tr(tools_only ? "backup.tool_modifiers" : "key_manager.modifiers"),
                rule_title(l ? a : b, rule),
                l ? rule_effect(a, *l) : tr("key_manager.inherit"),
                r ? rule_effect(b, *r) : tr("key_manager.inherit"),
                !l || !r || *l != *r,
                known};
        row.group_binding = with_groups && rule.tool;
        d.add(std::move(row), {[id](Values& out, const Values& src) {
                  const auto& [tool, layer, mask, sub] = id;
                  auto it = std::ranges::find_if(src.keys.rules, [&](const ModifierRule& rule) {
                      return rule.tool == tool && rule.layer == layer && rule.mask == mask && rule.subtool == sub;
                  });
                  if (it == src.keys.rules.end())
                      out.keys.inherit(tool, layer, mask, sub);
                  else
                      out.keys.assign(*it);
              }});
    }
    if (tools_only)
        return;
    auto field = [&](std::string_view caption, auto member, auto describe) {
        d.add({Area::Input, Kind::Modifiers, tr("key_manager.key_mapping"), tr(caption), describe(a, a.*member),
               describe(b, b.*member), a.*member != b.*member},
              {[member](Values& to, const Values& from) { to.keys.*member = from.keys.*member; }});
    };
    auto mapping = [](const InputProfile& p) {
        return tr(p.command_alt       ? "key_manager.as_alt_separate"
                  : p.command_control ? "key_manager.as_alt_as_ctrl"
                                      : "key_manager.as_alt_separate_2");
    };
    d.add({Area::Input, Kind::Modifiers, tr("key_manager.key_mapping"), tr("key_manager.mac_modifier_mapping"),
           mapping(a), mapping(b), a.command_alt != b.command_alt || a.command_control != b.command_control},
          {[](Values& to, const Values& from) {
              to.keys.command_alt = from.keys.command_alt;
              to.keys.command_control = from.keys.command_control;
          }});
    for (auto [bit, label] : {std::pair{16u, "key_manager.use_space_as_a_modifier"},
                              {8u, "backup.hand"},
                              {4u, "backup.magnify"},
                              {2u, "backup.left_hand"},
                              {1u, "backup.center"}}) {
        d.add({Area::Input, Kind::Modifiers, tr("key_manager.key_mapping"), tr(label), toggle(a.flags & bit),
               toggle(b.flags & bit), bool((a.flags ^ b.flags) & bit)},
              {[bit](Values& to, const Values& from) {
                  to.keys.flags = (to.keys.flags & ~bit) | (from.keys.flags & bit);
              }});
    }
    auto yes = [](const auto&, bool v) { return toggle(v); };
    field("key_manager.number_keys_page_through_light_table", &InputProfile::paging_enabled, yes);
    field("key_manager.number_keys_switch_drawings", &InputProfile::ordinary_digits, yes);
    for (auto [member, name] : {std::pair{&InputProfile::clone_mask, "key_manager.drag_to_duplicate"},
                                {&InputProfile::float_mask, "key_manager.drag_to_float"},
                                {&InputProfile::select_mask, "key_manager.select_multiple_cels"},
                                {&InputProfile::rotate_mask, "key_manager.snap_rotation"},
                                {&InputProfile::zoom_out_mask, "key_manager.zoom_out"},
                                {&InputProfile::shift_ink_mask, "key_manager.stroke_alternate"},
                                {&InputProfile::track_scroll_mask, "key_manager.scroll_tracks"},
                                {&InputProfile::range_mask, "key_manager.extend_range"},
                                {&InputProfile::transform_frame_mask, "key_manager.transform_frame"},
                                {&InputProfile::transform_points_mask, "key_manager.transform_points"},
                                {&InputProfile::transform_ring_mask, "key_manager.transform_ring"}})
        field(name, member, [](const auto& p, unsigned mask) { return p.modifier_name(mask); });
}
void compare_shortcuts(Comparison& d, bool tools_only, bool with_groups) {
    const auto& a = d.left.keys;
    const auto& b = d.right.keys;
    auto x = bindings(a), y = bindings(b);
    for (auto& [id, _] : y)
        x.try_emplace(id);
    for (const auto& [id, left] : x) {
        if (tools_only && !id.tool)
            continue;
        const bool exists = y.contains(id);
        const auto& right = y[id];
        const auto& p = exists ? b : a;
        auto section = id.tool ? tr(tools_only ? "backup.tool_shortcuts" : "key_manager.tools_2")
                               : command_section({id.name, 0, 0, id.scope});
        const bool available =
            exists || id.name.starts_with("AUTO_") || (with_groups && id.tool && palette_binding(id.name)) ||
            (id.tool && !id.subtool.empty() && a.slot(id.subtool) && (with_groups || !a.slot(id.subtool)->owns_tip()));
        Row row{Area::Input,
                tools_only ? Kind::Tools : Kind::Shortcuts,
                section,
                id.title(p),
                key_label(a, left),
                key_label(b, right),
                left != right,
                available};
        row.group_binding = with_groups && id.tool;
        d.add(std::move(row), {[id](Values& to, const Values& from) { replace_binding(id, to.keys, from.keys); }, id});
    }
    if (tools_only)
        return;
    std::set<std::string> names;
    for (const auto* p : {&a, &b})
        for (auto& action : p->actions)
            names.insert(action.id);
    for (const auto& name : names) {
        auto get = [&](const auto& p) -> const AutoAction* {
            auto it = std::ranges::find(p.actions, name, &AutoAction::id);
            return it == p.actions.end() ? nullptr : &*it;
        };
        auto l = get(a), r = get(b);
        d.add({Area::Input, Kind::Shortcuts, tr("key_manager.auto_actions"), display_title((r ? r : l)->title),
               action_label(a, l), action_label(b, r), !l || !r || *l != *r},
              {[name](Values& to, const Values& from) {
                  auto item = std::ranges::find(from.keys.actions, name, &AutoAction::id);
                  std::erase_if(to.keys.actions, [&](const auto& a) { return a.id == name; });
                  if (item != from.keys.actions.end()) {
                      to.keys.actions.push_back(*item);
                      if (std::ranges::find(to.keys.menu, name, &Binding::name) == to.keys.menu.end())
                          to.keys.menu.push_back({name});
                  } else
                      std::erase_if(to.keys.menu, [&](const auto& b) { return b.name == name; });
              }});
    }
}
auto slots(const Values& state, const Json& profile) {
    std::map<std::string, Json> result;
    for (auto slot : profile.at("subtools")) {
        slot.erase("selected");
        const auto id = slot.at("id").get<std::string>();
        if (auto* row = state.keys.slot(id); row && row->owns_tip())
            slot.erase("title");
        result.emplace(id, std::move(slot));
    }
    return result;
}
std::string slot_label(const Subtool* slot) {
    if (!slot)
        return tr("backup.absent");
    auto label = display_title(slot->title);
    if (const auto* output = slot->output())
        label += "  ·  " + display_title(output->title) + "  /  " + tr(input_name(slot->options.process.input));
    if (slot->owns_tip() && slot->options.ink_style) {
        const auto& style = *slot->options.ink_style;
        label += "  ·  " + tr("brush.size") + " " + Json(style.size).dump();
        if (!style.tips.empty())
            label += "  ·  " + tr("backup.tips") + " × " + std::to_string(style.tips.size());
    }
    return label;
}
std::string option_title(const std::string& key) {
    static const std::map<std::string_view, std::string_view> names{
        {"title", "brush.name"},
        {"settings", "toolIO.title"},
        {"routing", "studioTools.output"},
        {"PenWidthPx", "brush.size"},
        {"PenWidthMm", "brush.size"},
        {"sizeMM", "brush.size"},
        {"PressureOn", "inspector.pressure"},
        {"pressure", "inspector.pressure"},
        {"InOn", "brush.taper_in"},
        {"OutOn", "brush.taper_out"},
        {"InLengthMm", "brush.taper_in_length"},
        {"InLengthPx", "brush.taper_in_length"},
        {"OutLengthMm", "brush.taper_out_length"},
        {"OutLengthPx", "brush.taper_out_length"},
        {"SamplingLevel", "pen.stabilizer"},
        {"SamplingOn", "key_manager.toggle_stabilization"},
        {"MagnetOn", "key_manager.toggle_magnet"},
        {"MagnetPower", "backup.magnet"},
        {"SyncViewScale", "key_manager.set_eraser_size_in_screen_units"},
        {"input", "studioTools.source"},
        {"output", "studioTools.output"},
        {"placePoints", "pointEntry.point"},
        {"antialias", "pen.antialias"},
        {"tolerance", "fill.margin"},
        {"gap", "fill.gap"},
        {"VecEraserType", "key_manager.tool_properties_eraser"},
        {"initialInput", "backup.initial_input"},
        {"initialOutput", "backup.initial_output"},
        {"initialPoints", "pointEntry.point"},
        {"quick", "backup.quick"},
        {"material", "toolIO.tip"},
        {"brushSize", "brush.size"},
        {"sizeLocked", "pen.lockSize"},
        {"shelfGroup", "shelf.box"},
        {"toolbox", "backup.tool_group"}};
    if (auto it = names.find(key); it != names.end())
        return tr(it->second);
    for (auto prefix : {"studioTools.", "brush.", "inspector."}) {
        auto text = tr(prefix + key);
        if (text != prefix + key)
            return text;
    }
    return key;
}
std::string option_value(const std::string& name, const Json& v) {
    if (v.is_null())
        return tr("backup.absent");
    if (v.is_boolean() || (v.is_number_integer() && name.ends_with("On")))
        return tr(v == true || v == 1 ? "dialogs.on" : "dialogs.off");
    if (v.is_string()) {
        auto s = v.get<std::string>();
        if (name == "input" || name == "initialInput")
            return tr(s);
        if (name == "toolbox")
            if (auto family = native_tool(s))
                return tr(orb_group(*family).title);
        if (name == "output" || name == "initialOutput") {
            if (auto* desc = recipe(s))
                return display_title(desc->title);
        }
        return display_title(s);
    }
    auto text = v.dump();
    if (name.ends_with("Px"))
        text += " px";
    if (name.ends_with("Mm") || name.ends_with("MM"))
        text += " mm";
    return text;
}
void tool_fields(Comparison& comparison, const std::string& id, const std::string& section, const Json& a,
                 const Json& b, const Json::json_pointer& path = Json::json_pointer{}) {
    std::set<std::string> fields;
    for (const auto* obj : {&a, &b})
        for (auto& [key, _] : obj->items())
            fields.insert(key);
    for (const auto& key : fields) {
        const auto loc = path / key;
        Json l = a.contains(key) ? a.at(key) : Json(nullptr);
        Json r = b.contains(key) ? b.at(key) : Json(nullptr);
        if (l == r)
            continue;
        if (key == "quick") {
            tool_fields(comparison, id, section + " · " + tr("backup.quick"), l.is_null() ? Json::object() : l,
                        r.is_null() ? Json::object() : r, loc);
            continue;
        }
        // An output and its compatible input are one choice. Independent
        // controls within a matching output can be restored individually.
        const bool route =
            key == "routing" && (l.is_null() || r.is_null() || l.value("output", "") != r.value("output", ""));
        if (!route && l.is_object() && r.is_object()) {
            tool_fields(comparison, id, section, l, r, loc);
            continue;
        }
        auto pretty = [&](const Json& v, const Values& source) {
            if (route)
                return slot_label(source.keys.slot(id));
            if (key == "material" && v.is_string())
                if (auto* material = source.keys.slot(v.get_ref<const std::string&>()))
                    return display_title(material->title);
            if (key == "toolbox" && v.is_null())
                return tr(orb_group(source.keys.slot(id)->tool).title);
            return option_value(key, v);
        };
        auto label = option_title(key);
        if (path == Json::json_pointer("/quick")) {
            auto slash = key.find('/');
            if (slash != std::string::npos)
                label = tr(key.substr(0, slash)) + " · " + tr(key.substr(slash + 1));
        }
        if (key.ends_with("Px"))
            label += " (px)";
        if (key.ends_with("Mm") || key.ends_with("MM"))
            label += " (mm)";
        comparison.add(
            {Area::Input, Kind::Tools, section, label, pretty(l, comparison.left), pretty(r, comparison.right), true},
            {{}, {}, id, Change::Field{loc.to_string(), std::move(l), std::move(r)}});
    }
}
void compare_tools(Comparison& d) {
    const auto a = exchange::parse(d.left.keys.encoded(d.left.tools));
    const auto b = exchange::parse(d.right.keys.encoded(d.right.tools));
    auto x = slots(d.left, a), y = slots(d.right, b);
    for (auto& [key, _] : y)
        x.try_emplace(key);
    for (auto& [id, left] : x) {
        auto& right = y[id];
        auto l = d.left.keys.slot(id), r = d.right.keys.slot(id);
        const auto& item = r ? *r : *l;
        const bool available = l && r ? l->tool == r->tool
                               : l    ? !l->owns_tip() || (d.left.complete_groups && l->options.ink_style)
                                      : !r->owns_tip() || d.left.complete_groups || d.saved.keys.slot(id) == nullptr;
        if (left != right && l && r && available && l->recipe_id == r->recipe_id) {
            tool_fields(d, id, tool_name(item.tool) + " · " + display_title(item.title), left, right);
            continue;
        }
        d.add({Area::Input, Kind::Tools, tool_name(item.tool), display_title(item.title), slot_label(l), slot_label(r),
               left != right, available},
              {[id](Values& dest, const Values& src) {
                   const auto* from = src.keys.slot(id);
                   auto* to = dest.keys.edit_slot(id);
                   if (from) {
                       if (!to) {
                           dest.keys.subtools.push_back(*from);
                           dest.keys.removed_defaults.erase(id);
                           dest.keys.selected.try_emplace(from->tool, id);
                           if (auto brush = src.brushes.find(id); brush != src.brushes.end())
                               dest.brushes[id] = brush->second;
                           if (std::ranges::find(dest.keys.tools, id, &Binding::subtool) == dest.keys.tools.end())
                               dest.keys.tools.push_back({tool_code(from->tool), 0, 0, {}, id});
                       } else {
                           auto style = to->options.ink_style;
                           *to = *from;
                           if (to->owns_tip())
                               to->options.ink_style = std::move(style);
                           if (!to->material.empty())
                               if (auto* tip = dest.keys.slot(to->material))
                                   to->bind_material(*tip);
                       }
                   } else if (to) {
                       // Resolve references after all chosen routes and actions are projected.
                       dest.removed_slots.insert(id);
                       if (src.keys.removed_defaults.contains(id))
                           dest.keys.removed_defaults.insert(id);
                       dest.brushes.erase(id);
                   }
               },
               {},
               id});
    }
    for (auto key : {"selectionTools", "presets"})
        if (a.contains(key) && b.contains(key))
            tool_fields(
                d, {},
                tr(key == std::string_view("selectionTools") ? "selection.vectorLines" : "key_manager.tool_options"),
                a.at(key), b.at(key), Json::json_pointer{} / key);
}
}  // namespace

std::string Target::title(const InputProfile& p) const {
    return command_title(p, {name, 0, 0, scope, subtool});
}
void Comparison::input(Kind kind) {
    const bool complete = left.complete_groups && (kind == Kind::All || kind == Kind::Tools);
    if (kind == Kind::All || kind == Kind::Shortcuts || complete)
        compare_shortcuts(*this, kind == Kind::Tools, complete);
    if (kind == Kind::All || kind == Kind::Modifiers || complete)
        compare_rules(*this, kind == Kind::Tools, complete);
    if (kind == Kind::All || kind == Kind::Tools)
        compare_tools(*this);
    if (complete)
        tool_groups();
}
void Comparison::extensions(App& app) {
    auto list = app.plugins.entries();
    auto names = left.extensions;
    for (auto& [id, _] : right.extensions)
        names.try_emplace(id, false);
    for (auto& [id, enabled] : names) {
        auto it = std::ranges::find(list, id, &PluginInfo::id);
        const bool present = it != list.end();
        const bool current = present && it->active;
        add({Area::Extensions, Kind::Extensions, tr("backup.extensions"), present ? it->title : id, toggle(enabled),
             present ? toggle(current) : tr("backup.missing"), enabled != current || !present, present},
            {[id](Values& dest, const Values& source) {
                auto it = source.extensions.find(id);
                dest.extensions[id] = it != source.extensions.end() && it->second;
            }});
    }
}
void Comparison::build(Manager& m, App& app, Kind kind) {
    if (m.origin != Origin::Input && (kind == Kind::All || kind == Kind::Environment))
        preferences(app, kind == Kind::All && left.complete_groups);
    input(kind);
    if (kind == Kind::All || kind == Kind::Tools)
        brush_options();
    if (m.session())
        project_options(app);
    if (m.origin != Origin::Input && (kind == Kind::All || kind == Kind::Extensions))
        extensions(app);
    if (m.origin == Origin::Preferences) {
        std::vector<Change> editable;
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (rows[i].area == Area::Environment)
                editable.push_back(std::move(changes[i]));
        std::erase_if(rows, [](const auto& row) { return row.area != Area::Environment; });
        changes = std::move(editable);
    }
    m.rows = std::move(rows);
    m.differences = true;
    m.kind = kind == Kind::Tools ? Kind::Tools : Kind::All;
    m.scroll = 0;
    m.picked = m.conflict = 0;
    m.query.clear();
    m.filter.clear();
    m.notice.clear();
    m.conflicts.clear();
    m.detail.reset();
    stage(m);
}
void Comparison::project(const Manager& m, Values& live, Values& disk) const {
    for (std::size_t i = 0; i < m.rows.size(); ++i) {
        const auto& r = m.rows[i];
        if (r.selected == Side::Unset || !r.available || !r.different)
            continue;
        const auto& change = changes[i];
        auto take = [&](Values& target) {
            if (change.field)
                target.tool_edits[change.slot][change.field->path] =
                    r.selected == Side::Left ? change.field->left : change.field->right;
            else
                change.take(target, r.selected == Side::Left ? left : right);
        };
        if (r.selected == Side::Left)
            take(live);
        if (m.session() ? r.selected == Side::Right : r.selected == Side::Left)
            take(disk);
    }
}
void Comparison::stage(Manager& m) {
    for (auto& row : m.rows)
        row.conflict = false;
    m.conflicts.clear();
    problems.clear();
    m.picked = std::ranges::count_if(m.rows, [](const Row& row) { return row.selected != Side::Unset; });
    std::vector<std::size_t> affected;
    for (std::size_t i = 0; i < changes.size(); ++i)
        if (changes[i].target && m.rows[i].selected != Side::Unset)
            affected.push_back(i);
    if (affected.empty()) {
        decisions.clear();
        m.conflict = 0;
        return;
    }
    // Only project shortcuts while choosing sides. A brush texture or a
    // partially selected tool dependency is irrelevant to a key conflict.
    Values live, disk;
    live.keys = right.keys;
    disk.keys = saved.keys;
    for (auto i : affected) {
        const auto side = m.rows[i].selected;
        if (side == Side::Left)
            changes[i].take(live, left);
        if (m.session() ? side == Side::Right : side == Side::Left)
            changes[i].take(disk, m.session() ? right : left);
    }
    using Collision = std::pair<Chord, std::set<Target>>;
    std::map<Collision, unsigned> conflicts;
    auto scan = [&](const InputProfile& next, const InputProfile& previous, unsigned side) {
        auto before = owners(previous);
        for (auto& [chord, list] : owners(next)) {
            if (list.size() <= 1 || list == before[chord])
                continue;
            conflicts[{chord, list}] |= side;
        }
    };
    scan(live.keys, right.keys, 1);
    scan(disk.keys, saved.keys, 2);
    for (auto& [collision, side] : conflicts) {
        auto& [chord, list] = collision;
        Resolution problem{chord, {list.begin(), list.end()}};
        problem.live = side & 1;
        problem.saved = side & 2;
        Conflict issue;
        issue.caption = live.keys.describe(chord.key, chord.mods);
        if (m.session() && side != 3)
            issue.caption += "  ·  " + tr(side == 1 ? "backup.current" : "top.save");
        Json signature = Json::array({chord.scope, chord.key, chord.mods, side});
        for (const auto& id : list) {
            signature.push_back({id.tool, id.name, id.subtool});
            auto title = id.title(!id.subtool.empty() && !live.keys.slot(id.subtool) ? left.keys : live.keys);
            issue.caption += "  ·  " + title;
            issue.solutions.push_back(tr("backup.assign") + title);
        }
        issue.key = signature.dump();
        problem.cycle = std::ranges::all_of(list, [](const Target& t) { return t.tool && (native_tool(t.name).has_value() || palette_binding(t.name)); });
        if (problem.cycle)
            issue.solutions.push_back(tr("key_manager.share_and_cycle"));
        issue.solutions.push_back(tr("backup.skip_conflict"));
        issue.solution = decisions[issue.key];
        for (std::size_t i = 0; i < changes.size(); ++i)
            if (changes[i].target && list.contains(*changes[i].target))
                m.rows[i].conflict = true;
        problems.push_back(std::move(problem));
        m.conflicts.push_back(std::move(issue));
    }
    std::erase_if(decisions, [&](const auto& item) {
        return std::ranges::find(m.conflicts, item.first, &Conflict::key) == m.conflicts.end();
    });
    if (m.conflict >= m.conflicts.size())
        m.conflict = 0;
}
void Manager::update_conflicts() {
    notice.clear();
    comparison->stage(*this);
}
void Manager::choose(Side side, std::optional<std::size_t> row) {
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (row && *row != i)
            continue;
        auto& r = rows[i];
        if (!r.different || !r.available)
            continue;
        r.selected = row && r.selected == side ? Side::Unset : side;
    }
    update_conflicts();
}
void Manager::resolve(std::size_t solution) {
    auto& c = conflicts.at(conflict);
    if (solution == c.solutions.size()) {
        const auto& owners = comparison->problems.at(conflict).owners;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            auto& target = comparison->changes[i].target;
            if (target && std::ranges::find(owners, *target) != owners.end())
                rows[i].selected = Side::Unset;
        }
        update_conflicts();
        return;
    }
    if (solution > c.solutions.size())
        return;
    comparison->decisions[c.key] = c.solution = solution;
    notice = solution ? tr("backup.staged") : std::string{};
}
bool Manager::ready() const {
    return picked && std::ranges::none_of(conflicts, [](auto& c) { return !c.solution; });
}
std::vector<std::size_t> Manager::visible() const {
    std::vector<std::size_t> result;
    auto search = ascii_lower(filter);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& r = rows[i];
        if ((differences && !r.different && !r.conflict) ||
            (kind != Kind::All && kind != r.kind && !(kind == Kind::Tools && r.group_binding)))
            continue;
        if (!search.empty() &&
            ascii_lower(r.section + " " + r.title + " " + r.left + " " + r.right).find(search) == std::string::npos)
            continue;
        result.push_back(i);
    }
    return result;
}
}  // namespace retas::studio::config
