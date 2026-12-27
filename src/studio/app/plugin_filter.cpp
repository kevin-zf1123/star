#include "plugin_store.hpp"
#ifndef RETAS_MOBILE
#include <algorithm>
#include <utility>
namespace retas::studio {
namespace {
using ui::Rect;
using ui::Id;
using ui::Widget;
using ui::Kind;
void dialog_frame(App& app, Rect area, const char* name, std::function<void()> cancel) {
    Widget modal{Dlg, 0, Kind::Modal, area, 22};
    modal.radius = ui::design::radius.dialog;
    app.settings_modal(std::move(modal), SettingsClose, cancel, {area.w - 44, 8, 32, 32});
    app.label(310, Dlg, {15, 9, area.w - 68, 32}, tr(name), 17);
}
void list_background(App& app, Rect area) {
    Widget box{app.dynamic_id++, Dlg, Kind::Canvas, area};
    box.hit_test = [](auto, auto) { return false; };
    box.paint = [&app](auto& p, Rect bounds) {
        auto palette = ui::palette(app.scene().theme());
        p.box(bounds, palette.background, 5, palette.edge, 1);
    };
    app.put(std::move(box));
}
}  // namespace
void App::ExtensionManager::filter_panel(App& app, Rect area) {
    auto self = app.extension_manager;
    auto& scene = app.scene();
    auto cancel = [self, &app] { self->dismiss(app); };
    dialog_frame(app, area, "plugins.filter_title", cancel);
    const auto w = area.w, h = area.h;
    sdk::LabelSet tags, authors;
    std::set<std::string> parents;
    for (auto& [key, entry] : plan.rows) {
        auto item = entry.plugin();
        if (!item && entry.local)
            item = &*entry.local;
        if (!item)
            continue;
        const auto& spec = *item->details;
        tags.insert(entry.labels().begin(), entry.labels().end());
        authors.insert(spec.authors.begin(), spec.authors.end());
        for (auto& dep : spec.requirements)
            if (plan.rows.contains(dep.plugin))
                parents.insert(dep.plugin);
    }
    for (auto& side : {&editing.include, &editing.exclude}) {
        tags.insert(side->tags.begin(), side->tags.end());
        authors.insert(side->authors.begin(), side->authors.end());
    }
    std::vector<std::pair<std::string, std::string>> parent_rows;
    for (auto& id : parents) {
        const auto& row = plan.rows.at(id);
        auto* item = row.plugin();
        if (!item && row.local)
            item = &*row.local;
        if (item)
            parent_rows.emplace_back(item->title + " (" + id + ")", id);
    }
    std::ranges::sort(parent_rows, [](auto& a, auto& b) { return sdk::LabelOrder{}(a.first, b.first); });
    std::vector<std::string> names{tr("plugins.show_all")}, values{""};
    size_t selected_index = 0;
    for (auto& [name, id] : parent_rows) {
        if (id == editing.dependency)
            selected_index = names.size();
        names.push_back(name);
        values.push_back(id);
    }
    if (!selected_index)
        editing.dependency.clear();
    float split = w * .61f;
    const float parent_label = std::min(split * .36f, ui::design::label_width(tr("plugins.dependencies"), 13) + 15);
    app.label(app.dynamic_id++, Dlg, {15, 46, parent_label, 29}, tr("plugins.dependencies"));
    app.dropdown(PluginManagerRelated, Dlg, {15 + parent_label, 46, split - parent_label - 24, 29}, names,
                 selected_index, [self, values](size_t i) { self->editing.dependency = values.at(i); });
    app.label(app.dynamic_id++, Dlg, {split + 4, 46, 58, 29}, tr("sdk.search"));
    Widget search{PluginManagerSearch, Dlg, Kind::TextField, {split + 61, 46, w - split - 76, 29}, 0, editing.search};
    search.tip = search.accessible_name = tr("plugins.find");
    search.on_event = [self](auto& scene, Id id, const auto& e) {
        if (e.type == ui::Input::Change)
            self->editing.search = scene.get(id).text;
    };
    app.put(std::move(search));
    auto group = [&](bool include) {
        auto& selection = include ? editing.include : editing.exclude;
        const auto x = include ? 14.f : w * .5f + 6, width = w * .5f - 20;
        const auto base = include ? 0 : 2;
        const auto height = (h - 86 - 56 - 100) * .5f;
        app.label(app.dynamic_id++, Dlg, {x, 81, width, 25}, tr(include ? "plugins.include" : "plugins.exclude"), 14);
        app.dropdown(
            include ? PluginManagerInclude : PluginManagerExclude, Dlg, {x, 109, width, 28},
            {tr("plugins.match_all"), tr("plugins.match_any")}, selection.all ? 0 : 1,
            [self, include](size_t n) { (include ? self->editing.include : self->editing.exclude).all = n == 0; });
        auto choices = [&](bool is_tag, Id owner, const sdk::LabelSet& values) {
            const auto& chosen = is_tag ? selection.tags : selection.authors;
            auto y = 140.f + (is_tag ? 0 : height + 25);
            app.label(app.dynamic_id++, Dlg, {x + 1, y, width, 22}, tr(is_tag ? "plugins.tags" : "plugins.author"), 12);
            Rect list{x, y + 22, width, height};
            list_background(app, list);
            app.put({owner, Dlg, Kind::Group, list.inset(2)});
            float top = 1;
            for (const auto& value : values) {
                Widget item{app.dynamic_id++, owner, Kind::Button, {1, top, width - 17, 25}};
                item.plain = true;
                item.selected = chosen.contains(value);
                item.tip = item.accessible_name = value;
                item.paint = [value, checked = item.selected, &app](auto& p, Rect r) {
                    auto colors = ui::palette(app.scene().theme());
                    Rect mark{r.x + 5, r.y + (r.h - 14) * .5f, 14, 14};
                    p.box(mark, checked ? colors.accent : colors.panel, 3, checked ? colors.accent : colors.secondary,
                          1);
                    if (checked)
                        glyph(p, mark, Glyph::Check, colors.on_accent, 12);
                    p.text({r.x + 26, r.y, r.w - 29, r.h}, ui::design::ellipsize(value, r.w - 29, 13), colors.ink, 13);
                };
                item.on_event = [self, &app, value, is_tag, include](auto&, Id, const auto& e) {
                    if (e.type != ui::Input::Action)
                        return;
                    auto& group = include ? self->editing.include : self->editing.exclude;
                    auto& set = is_tag ? group.tags : group.authors;
                    if (!set.erase(value))
                        set.insert(value);
                    app.rebuild = true;
                };
                app.put(std::move(item));
                top += 26;
            }
            if (values.empty())
                app.label(app.dynamic_id++, owner, {8, 0, width - 18, std::min(27.f, height - 4)}, "—");
            scene.set_vertical_scroll(owner, top, filter_scroll[base + (is_tag ? 0 : 1)], 26);
        };
        choices(true, include ? PluginManagerIncludeTags : PluginManagerExcludeTags, tags);
        choices(false, include ? PluginManagerIncludeAuthors : PluginManagerExcludeAuthors, authors);
    };
    group(true);
    group(false);
    app.dropdown(PluginManagerState, Dlg, {14, h - 43, 104, 29},
                 {tr("plugins.all"), tr("plugins.enabled"), tr("plugins.disabled"), tr("plugins.uninstalled")},
                 size_t(editing.state), [self](size_t n) { self->editing.state = int(n); });
    app.button(
        PluginManagerPending, Dlg, {125, h - 43, 100, 29}, tr("plugins.pending"),
        [self, &app] {
            self->editing.pending_only = !self->editing.pending_only;
            app.rebuild = true;
        },
        editing.pending_only);
    app.button(PluginManagerFilterCancel, Dlg, {w - 217, h - 44, 96, 30}, tr("dialogs.cancel"), cancel);
    app.button(
        PluginManagerFilterOK, Dlg, {w - 111, h - 44, 96, 30}, tr("plugins.ok"),
        [self, &app] {
            self->filter = self->editing;
            self->mark_anchor.reset();
            self->reveal = true;
            self->page = Page::List;
            app.rebuild = true;
        },
        true);
}
void App::ExtensionManager::tag_panel(App& app, Rect area) {
    auto self = app.extension_manager;
    auto cancel = [self, &app] { self->dismiss(app); };
    dialog_frame(app, area, "plugins.edit_tags", cancel);
    auto& row = plan.rows.at(selected);
    auto& authored = row.plugin()->details->tags;
    const auto& values = editing_tags ? *editing_tags : authored;
    auto w = area.w, h = area.h;
    auto enabled = [&] {
        return !tag_text.empty() && tag_text.size() <= 256 && values.size() < 64 &&
               tag_text.find('\0') == std::string::npos &&
               !sdk::LabelSet(values.begin(), values.end()).contains(tag_text);
    };
    auto tip = tr("plugins.tag_hint");
    app.label(app.dynamic_id++, Dlg, {16, 45, w - 32, 25},
              ui::design::ellipsize(row.plugin()->title + "  ·  " + tip, w - 32, 12), 12);
    Widget field{PluginManagerTagEntry, Dlg, Kind::TextField, {16, 76, w - 135, 31}, 0, tag_text};
    field.tip = field.accessible_name = tip;
    field.on_event = [self](auto& scene, Id id, const ui::Event& e) {
        if (e.type != ui::Input::Change)
            return;
        auto& input = self->tag_text;
        input = scene.get(id).text;
        const auto& tags =
            self->editing_tags ? *self->editing_tags : self->plan.rows.at(self->selected).plugin()->details->tags;
        scene.set_enabled(PluginManagerTagAdd, !input.empty() && input.size() <= 256 &&
                                                   input.find('\0') == std::string::npos && tags.size() < 64 &&
                                                   !sdk::LabelSet(tags.begin(), tags.end()).contains(input));
    };
    app.put(std::move(field));
    app.button(
        PluginManagerTagAdd, Dlg, {w - 111, 76, 95, 31}, tr("plugins.add_tag"),
        [self, &app] {
            if (!self->editing_tags)
                self->editing_tags = self->plan.rows.at(self->selected).plugin()->details->tags;
            self->editing_tags->push_back(std::exchange(self->tag_text, {}));
            self->focus_tag = true;
            self->details_scroll = 10000;
            self->last_details.clear();
            app.rebuild = true;
        },
        false, enabled());
    if (std::exchange(focus_tag, false))
        app.scene().focus(PluginManagerTagEntry);
    Rect list{16, 119, w - 32, h - 179};
    list_background(app, list);
    app.put({PluginManagerDetails, Dlg, Kind::Group, list.inset(2)});
    last_details = selected;
    float top = 2;
    for (size_t i = 0; i < values.size(); ++i) {
        auto text = values[i];
        Widget name{app.dynamic_id++,
                    PluginManagerDetails,
                    Kind::Label,
                    {8, top, w - 123, 29},
                    0,
                    ui::design::ellipsize(text, w - 123, 13)};
        name.tip = name.accessible_name = text;
        app.put(std::move(name));
        app.icon(app.dynamic_id++, PluginManagerDetails, {w - 81, top, 27, 27}, Glyph::Close,
                 tr("plugins.remove_tag") + "  " + text, [self, i, &app] {
                     if (!self->editing_tags)
                         self->editing_tags = self->plan.rows.at(self->selected).plugin()->details->tags;
                     self->editing_tags->erase(self->editing_tags->begin() + i);
                     app.rebuild = true;
                 });
        top += 31;
    }
    app.scene().set_vertical_scroll(PluginManagerDetails, top, details_scroll, 31);
    app.button(PluginManagerTagReset, Dlg, {16, h - 47, 168, 31}, tr("plugins.original_tags"), [self, &app] {
        self->editing_tags.reset();
        self->details_scroll = 0;
        self->last_details.clear();
        app.rebuild = true;
    });
    app.button(PluginManagerFilterCancel, Dlg, {w - 222, h - 47, 100, 31}, tr("dialogs.cancel"), cancel);
    app.button(
        PluginManagerTagSave, Dlg, {w - 115, h - 47, 99, 31}, tr("plugins.ok"),
        [self, &app] {
            auto& change = self->plan.rows.at(self->selected);
            change.tags = self->editing_tags;
            if (change.tags && *change.tags == change.plugin()->details->tags)
                change.tags.reset();
            self->page = Page::List;
            self->notice = tr("plugins.pending_hint");
            app.rebuild = true;
        },
        true);
}
}  // namespace retas::studio
#endif
