#include "app.hpp"
#include <algorithm>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Widget;
using ui::Kind;
using Box = ui::Rect;
Tool family_of(Tool t) {
    return t == Tool::Ink ? Tool::Pen : t;
}
struct Item {
    Tool tool;
    std::string id;
};
void select_item(InputEditor& e, Tool t, const std::string& id) {
    e.editing_group = t;
    e.editing_subtool = id;
    e.tool_name.clear();
    e.hint.clear();
}
}  // namespace

void App::open_tool_manager() {
    if (gesture || helper_drag || dragging || opening.valid() || dialog)
        return;
    open_shortcuts(false);
    if (key_editor)
        key_editor->target = 3;
}
void App::tool_manager(Id parent, Box box) {
    auto& e = *key_editor;
    auto& p = e.profile;
    const float w = box.w - 24;
    std::vector<Item> matches;
    std::vector<std::string> labels;
    std::vector<Tool> groups;
    std::vector<std::string> titles;
    const auto group = family_of(e.editing_group);
    const auto filter = ascii_lower(e.applied_search);
    auto add = [&](Tool t, const std::string& id, std::string label) {
        auto family = family_of(t);
        const auto title = tool_name(family);
        if (std::ranges::find(groups, family) == groups.end()) {
            groups.push_back(family);
            titles.push_back(title);
        }
        if (filter.empty()) {
            if (family != group)
                return;
        } else {
            if (ascii_lower(title + " " + label).find(filter) == std::string::npos)
                return;
            label = title + "  /  " + label;
        }
        labels.push_back(std::move(label));
        matches.push_back({t, id});
    };
    for (unsigned i = 0; i <= unsigned(Tool::Last); ++i) {
        auto t = Tool(i);
        bool any = false;
        for (auto& item : p.subtools)
            if (item.tool == t && item.original()) {
                add(t, item.id, display_title(item.title));
                any = true;
            }
        if (!any && t != Tool::Ink && native_output(t))
            add(t, {}, tool_name(t));
    }
    auto group_it = std::ranges::find(groups, group);
    if (group_it == groups.end() && !groups.empty()) {
        select_item(e, groups.front(), std::string(p.current(groups.front())));
        rebuild = true;
        return;
    }
    auto filter_now = [this] {
        auto& e = *key_editor;
        e.applied_search = e.search_text;
        e.hint.clear();
        rebuild = true;
    };
    const auto side = std::min(w * .34f, 83.f);
    label(25820, Dlg, {20, 46, side - 3, 32}, tr("toolIO.search"), 12);
    Widget field{25803, Dlg, Kind::TextField, {17 + side, 46, w - 94 - side, 32}, 0, e.search_text};
    field.tip = field.accessible_name = tr("toolIO.filter");
    field.on_event = [this, filter_now](auto& scene, Id id, const auto& ev) {
        if (ev.type == ui::Input::Change)
            key_editor->search_text = scene.get(id).text;
        if (ev.type == ui::Input::Action)
            filter_now();
    };
    put(std::move(field));
    button(25804, Dlg, {w - 71, 46, 70, 32}, tr("toolIO.find"), filter_now);
    icon(
        25805, Dlg, {w + 4, 46, 31, 32}, Glyph::Close, tr("toolIO.all"),
        [this, filter_now] {
            key_editor->search_text.clear();
            filter_now();
        },
        false, !filter.empty() || !e.search_text.empty(), 15);
    if (matches.empty() && filter.empty()) {
        label(25824, parent, {12, 16, w, 35}, tr("toolIO.empty"));
        return;
    }
    float y = 2;
    auto line = [&](Id id, const char* name, std::vector<std::string> names, std::size_t index, auto change) {
        label(id + 40, parent, {13, y, side - 3, 31}, tr(name), 12);
        dropdown(id, parent, {12 + side, y, w - side, 31}, std::move(names), index, change, true);
        y += 37;
    };
    line(25801, "toolIO.family", std::move(titles), std::size_t(group_it - groups.begin()), [this, groups](auto i) {
        auto& e = *key_editor;
        auto t = groups.at(i);
        select_item(e, t, std::string(e.profile.current(t)));
        e.search_text.clear();
        e.applied_search.clear();
        rebuild = true;
    });
    if (matches.empty()) {
        label(25824, parent, {12, y, w, 35}, tr("toolIO.empty"));
        return;
    }
    auto it =
        std::ranges::find_if(matches, [&](auto& v) { return v.tool == e.editing_group && v.id == e.editing_subtool; });
    if (it == matches.end()) {
        it = matches.begin();
        select_item(e, it->tool, it->id);
        if (family_of(it->tool) != group)
            rebuild = true;
    }
    const auto selected = std::size_t(it - matches.begin());
    line(25802, "key_manager.sub_tool", std::move(labels), selected, [this, items = std::move(matches)](auto n) {
        auto& choice = items.at(n);
        select_item(*key_editor, choice.tool, choice.id);
        rebuild = true;
    });
    auto tool = e.editing_group;
    const auto id = e.editing_subtool;
    const auto* slot = p.slot(id);
    y += 8;
    auto out = routing_controls(tool, w, y, parent);
    if (out == Tool::Ink && slot && !slot->owns_tip()) {
        std::vector<std::string> ids, names;
        std::size_t current = 0;
        auto* bound = p.slot(slot->material);
        if (!bound || !bound->options.ink_style) {
            names.push_back(tr("brush.no_preset"));
            ids.emplace_back();
        }
        for (auto& ink : p.subtools)
            if (ink.owns_tip() && ink.options.ink_style) {
                if (slot->material == ink.id)
                    current = names.size();
                names.push_back(display_title(ink.title));
                ids.push_back(ink.id);
            }
        line(25813, "toolIO.tip", std::move(names), current, [this, id, ids](auto n) {
            auto& profile = key_editor->profile;
            if (auto* target = profile.edit_slot(id))
                if (auto* source = profile.slot(ids.at(n))) {
                    target->bind_material(*source);
                    key_editor->edited_slots.insert(id);
                    key_editor->dirty = rebuild = true;
                }
        });
    }
    const bool writable = project.active_id() && (slot ? supports(*slot) : supports_output(out));
    const auto status = !project.active_id() || home.visible ? "toolIO.noCanvas"
                        : writable                           ? "toolIO.available"
                                                             : "toolIO.inactive";
    label(25814, parent, {13, y, w - 3, 27}, tr(status), 12);
    y += 34;
    const auto name_width = w - std::min(w * .40f, 181.f) - 5;
    label(25821, parent, {13, y, side - 3, 33}, tr("toolIO.copyName"), 12);
    Widget name{25815, parent, Kind::TextField, {12 + side, y, name_width - side, 33}, 0, e.tool_name};
    name.accessible_name = name.tip = tr("studioTools.name");
    name.on_event = [this](auto& scene, Id id, const auto& event) {
        if (event.type == ui::Input::Change)
            key_editor->tool_name = scene.get(id).text;
    };
    put(std::move(name));
    button(
        25816, parent, {17 + name_width, y, w - name_width - 5, 33}, tr("studioTools.duplicate"),
        [this, id, tool] {
            auto& e = *key_editor;
            auto& profile = e.profile;
            const auto* source = id.empty() ? profile.ensure_slot(tool, e.tool_options) : profile.slot(id);
            if (!source)
                return;
            const auto base =
                e.tool_name.empty() ? display_title(source->title) + " " + tr("studioTools.suffix") : e.tool_name;
            auto name = base;
            for (std::size_t i = 2; std::ranges::any_of(
                     profile.subtools,
                     [&](auto& s) { return family_of(s.tool) == family_of(tool) && display_title(s.title) == name; });
                 ++i)
                name = base + " (" + std::to_string(i) + ")";
            auto key = profile.duplicate_tool(source->id, std::move(name));
            e.edited_slots.insert(key);
            if (profile.slot(key)->owns_tip())
                e.new_brushes.insert(key);
            select_item(e, tool, key);
            e.applied_search.clear();
            e.search_text.clear();
            e.expanded.insert(tool_code(family_of(tool)));
            e.hint = tr("toolIO.added");
            e.dirty = rebuild = true;
        },
        false,
        (!slot || !slot->owns_tip()) || (slot->options.ink_style && brush_book.ready && !brush_book.protected_file));
    y += 39;
    label(25817, parent, {13, y, w - 3, 26}, tr("toolIO.note"), 12);
}
}  // namespace retas::studio
