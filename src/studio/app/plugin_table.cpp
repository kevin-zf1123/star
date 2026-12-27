#include "plugin_store.hpp"
#ifndef RETAS_MOBILE
#include "studio_design.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Kind;
using ui::Rect;
using ui::Widget;
using ui::Input;
constexpr std::array<const char*, 7> headings{"plugins.name",    "plugins.version",      "plugins.state",
                                              "plugins.pending", "plugins.dependencies", "plugins.tags",
                                              "plugins.author"};
constexpr std::array<float, 7> weights{236, 80, 75, 93, 190, 130, 95};
constexpr float header_height = 30;
constexpr float check_width = 29;
using Cells = std::array<std::string, 7>;
using Columns = std::array<float, 8>;
std::string join_tags(const std::vector<std::string>& values) {
    std::string text;
    for (auto& value : values) {
        if (!text.empty())
            text += "、";
        text += value;
    }
    return text;
}
const PluginInfo* listed(const sdk::Change& row) {
    if (auto p = row.plugin())
        return p;
    return row.local ? &*row.local : nullptr;
}
Cells describe(const sdk::Plan& plan, const sdk::Change& row, bool issue, std::string& tip) {
    auto* item = listed(row);
    std::string name = item ? item->title : row.incoming->title.empty() ? row.incoming->source : row.incoming->title;
    std::string pending;
    if (issue)
        pending = tr("plugins.attention");
    else if (row.removed)
        pending = tr("plugins.remove");
    else if (row.skip)
        pending = tr("plugins.skip");
    else if (row.incoming && row.incoming->package && !row.use_local)
        pending = tr(row.enabled ? "plugins.enabled" : "plugins.disabled") + " " + item->details->release;
    else if (row.local && row.local->active != row.enabled)
        pending = tr(row.enabled ? "plugins.enabled" : "plugins.disabled");
    else if (row.changed())
        pending = tr("plugins." + row.operation());
    Cells cells{name, row.local ? row.local->details->release : "—",
                !row.local ? tr("plugins.uninstalled") : tr(row.local->active ? "plugins.enabled" : "plugins.disabled"),
                pending};
    if (!item) {
        tip = name;
        return cells;
    }
    std::vector<std::string> dependencies;
    tip = name + " · " + item->id;
    for (auto& dep : item->details->requirements) {
        auto found = plan.rows.find(dep.plugin);
        const auto* provider = found == plan.rows.end() ? nullptr : found->second.plugin();
        auto label = provider ? provider->title : dep.plugin;
        if (dep.optional)
            label += " (" + tr("plugins.optional") + ")";
        dependencies.push_back(label);
        auto state = !provider                 ? "plugins.missing"
                     : !dep.accepts(*provider) ? "plugins.incompatible"
                     : found->second.enabled   ? "plugins.enabled"
                                               : "plugins.disabled";
        tip +=
            "\n" + tr(dep.optional ? "plugins.optional" : "plugins.required") + " · " + dep.label() + " · " + tr(state);
    }
    cells[4] = join_tags(dependencies);
    cells[5] = join_tags(row.labels());
    cells[6] = join_tags(item->details->authors);
    if (!cells[5].empty())
        tip += "\n" + tr("plugins.tags") + " · " + cells[5];
    if (!cells[6].empty())
        tip += "\n" + tr("plugins.author") + " · " + cells[6];
    if (!item->details->description.empty())
        tip += "\n" + item->details->description;
    return cells;
}
void checkbox(App& app, Id id, Id parent, Rect box, bool checked, bool enabled, std::string name,
              std::function<void()> change) {
    Widget w{id, parent, Kind::Button, box, 3};
    w.plain = true;
    w.enabled = enabled;
    w.selected = checked;
    w.tip = w.accessible_name = std::move(name);
    w.paint = [&app, checked, enabled](auto& p, Rect r) {
        auto palette = ui::palette(app.scene().theme());
        auto b = Rect{r.x + (r.w - 15) / 2, r.y + (r.h - 15) / 2, 15, 15};
        const auto ink = checked ? palette.accent : enabled ? palette.secondary : palette.edge;
        p.box(b, checked ? ink : palette.background, 3, ink, 1);
        if (checked)
            glyph(p, b, Glyph::Check, palette.on_accent, 12);
    };
    w.on_event = [fn = std::move(change)](auto&, auto, const auto& e) {
        if (e.type == Input::Action)
            fn();
    };
    app.put(std::move(w));
}
}  // namespace
void App::ExtensionManager::row_menu(App& app, Id owner, ui::Point point, const std::string& key) {
    select(key);
    auto& row = plan.rows.at(key);
    bool installed = row.local.has_value() && !pending();
    auto self = app.extension_manager;
    std::vector<ui::MenuItem> items{
        {tr("plugins.filter_family"), "family", {}, !plan.dependents(key, false).empty()},
        {tr("plugins.full_one"), "backup", {}, installed},
        {tr("plugins.config_one"), "config", {}, installed},
        {},
        {tr("plugins.open_settings"), "settings", {}, row.local && row.local->active && bool(row.local->preferences)},
        {tr("plugins.edit_tags"), "tags", {}, row.editable()},
        {tr("plugins.details"), "details"},
        {tr("plugins.undo"), "undo", {}, row.changed() || bool(row.incoming)}};
    app.scene().invalidate(PluginManagerList);
    app.rebuild = true;
    app.scene().context_menu(owner, point, std::move(items), [self, &app, key](std::string_view op) {
        if (app.extension_manager != self || self->busy() || !self->plan.rows.contains(key))
            return;
        if (op == "family")
            self->family(app, key);
        else if (op == "backup")
            app.sdk_manager_backup(false, false);
        else if (op == "config")
            app.sdk_manager_backup(true, false);
        else if (op == "settings")
            app.sdk_open_preferences(key);
        else if (op == "tags")
            self->tag_page(app);
        else if (op == "details")
            self->details(app, key);
        else if (op == "undo") {
            self->plan.cancel_change(key);
            self->marked.erase(key);
        }
        app.rebuild = true;
    });
}
void App::ExtensionManager::table(App& app, Rect area, const sdk::Evaluation& evaluation) {
    auto self = app.extension_manager;
    auto& scene = app.scene();
    const auto palette = ui::design::colors(scene.theme());
    const auto& base = palette.base;
    const float data_width = area.w - check_width - 14;
    // Keep all seven columns whenever possible. Short names donate their unused
    // space to the free-form tags, authors and dependency names.
    const float width = std::max(746.f, data_width);
    std::array<float, 7> preferred{140, 68, 69, 84, 120, 115, 90};
    for (size_t i = 0; i < headings.size(); ++i)
        preferred[i] = std::max(preferred[i], ui::design::label_width(tr(headings[i]), 12) + 30);
    std::array<float, 7> desired = preferred;
    for (const auto& [key, row] : plan.rows) {
        const auto* item = listed(row);
        if (!item)
            continue;
        auto measure = [&](size_t column, const std::string& value) {
            desired[column] = std::max(desired[column], ui::design::label_width(value, 12) + 18.f);
        };
        measure(0, item->title);
        measure(1, item->details->release);
        measure(5, join_tags(row.labels()));
        measure(6, join_tags(item->details->authors));
        if (!item->details->requirements.empty())
            desired[4] = std::max(desired[4], weights[4]);
    }
    float sum = 0;
    for (float v : preferred)
        sum += v;
    float spare = std::max(width - sum, 0.f);
    for (auto column : {5, 6, 0, 1, 4}) {
        auto room = std::min({spare, desired[column] - preferred[column], weights[column] * 1.55f - preferred[column]});
        preferred[column] += room;
        spare -= room;
    }
    for (size_t i = 0; i < weights.size(); ++i)
        preferred[i] += spare * weights[i] / 899.f;
    float content_width = 0;
    for (size_t i = 0; i < preferred.size(); ++i) {
        if (column_widths[i] > 0)
            preferred[i] = column_widths[i];
        content_width += preferred[i];
    }
    const float extra = std::max(0.f, content_width - data_width);
    horizontal = std::clamp(horizontal, 0.f, extra);
    const float list_height = std::max(1.f, area.h - header_height - (extra > 0 ? 19 : 0) - 2);
    row_height = 29;
    const float stride = row_height;
    auto selected_it = std::ranges::find(visible, selected);
    if (reveal) {
        if (selected_it != visible.end()) {
            const auto top = float(selected_it - visible.begin()) * stride;
            scroll = std::clamp(scroll, std::clamp(top + stride - list_height, 0.f, top), top);
        } else
            scroll = 0;
        reveal = false;
    } else if (auto first = std::ranges::find(visible, first_visible); first != visible.end())
        scroll = float(first - visible.begin()) * stride + first_offset;
    Widget ground{app.dynamic_id++, Dlg, Kind::Canvas, area};
    ground.hit_test = [](auto, auto) { return false; };
    ground.paint = [base](auto& p, Rect r) {
        p.box(r, base.background, 5, base.edge, 1);
        p.box({r.x + 1, r.y + 1, r.w - 2, header_height}, base.elevated, 3);
        p.line({r.x, r.y + header_height}, {r.x + r.w, r.y + header_height}, base.edge, 1);
    };
    app.put(std::move(ground));
    app.put(
        {PluginManagerHeaderClip, Dlg, Kind::Group, {area.x + check_width, area.y + 1, data_width, header_height - 1}});
    Columns x{};
    x[0] = -horizontal;
    for (size_t i = 0; i < weights.size(); ++i)
        x[i + 1] = x[i] + preferred[i];
    for (size_t i = 0; i < headings.size(); ++i) {
        const auto sort = sdk::SortColumn(i);
        const bool active = filter.sort == sort;
        auto label = tr(headings[i]) + (active ? (filter.reverse ? "  ▼" : "  ▲") : "");
        Widget header{PluginManagerHeader + i,
                      PluginManagerHeaderClip,
                      Kind::Button,
                      {x[i], 0, x[i + 1] - x[i], header_height - 1}};
        header.accessible_name = label;
        header.tip = tr(headings[i]);
        header.plain = true;
        header.paint = [label, base, active](auto& p, Rect r) {
            p.text({r.x + 7, r.y, r.w - 10, r.h}, ui::design::ellipsize(label, r.w - 10, 12),
                   active ? base.accent : base.ink, 12);
            p.line({r.x + r.w - 1, r.y + 5}, {r.x + r.w - 1, r.y + r.h - 5}, base.edge, 1);
        };
        header.on_event = [self, &app, sort](auto&, Id, const ui::Event& event) {
            if (event.type != Input::Action)
                return;
            auto& f = self->filter;
            f.reverse = f.sort == sort && !f.reverse;
            f.sort = sort;
            self->mark_anchor.reset();
            self->reveal = true;
            app.rebuild = true;
        };
        app.put(std::move(header));
        const auto edge = x[i + 1];
        Widget grip{
            PluginManagerDivider + i, PluginManagerHeaderClip, Kind::Canvas, {edge - 4, 0, 8, header_height - 1}, 2};
        grip.tip = tr("plugins.resize_column");
        grip.on_event = [self, &app, i, edge, span = preferred[i], fit = desired[i]](auto& scene, Id handle,
                                                                                     const ui::Event& e) {
            if (e.type == Input::Down) {
                scene.claim_drag();
                self->separator_start = e.position.x;
                self->separator_width = e.clicks >= 2 ? -1.f : span;
            } else if (e.type == Input::Move && scene.captured() == handle && self->separator_width > 0) {
                auto width = std::clamp(self->separator_width + e.position.x - self->separator_start, 48.f, 900.f);
                scene.set_bounds(handle, {edge - 4 + width - span, 0, 8, header_height - 1});
            } else if (e.type == Input::Up && self->separator_width != 0) {
                self->column_widths[i] = std::clamp(
                    self->separator_width < 0 ? fit : self->separator_width + e.position.x - self->separator_start,
                    48.f, 900.f);
                self->separator_width = 0;
                app.rebuild = true;
            } else if (e.type == Input::Cancel) {
                self->separator_width = 0;
                app.rebuild = true;
            }
        };
        grip.paint = [&app](auto& p, Rect r) {
            auto colors = ui::palette(app.scene().theme());
            p.box({r.x + 3, r.y + 5, 1, r.h - 10}, colors.edge);
        };
        app.put(std::move(grip));
    }
    bool all = !visible.empty() && std::ranges::all_of(visible, [&](auto& id) { return marked.contains(id); });
    checkbox(app, PluginManagerCheckAll, Dlg, {area.x + 1, area.y + 1, check_width - 1, header_height - 1}, all,
             !busy() && !visible.empty(), tr("plugins.select_visible"), [self, &app, all] {
                 for (auto& id : self->visible)
                     if (all)
                         self->marked.erase(id);
                     else
                         self->marked.insert(id);
                 self->mark_anchor.reset();
                 app.rebuild = true;
             });
    app.put({PluginManagerList, Dlg, Kind::Group, {area.x + 1, area.y + header_height, area.w - 2, list_height}});
    if (extra > 0)
        app.slider(PluginManagerScrollX, Dlg, {area.x + check_width, area.y + area.h - 20, data_width, 18}, 0, extra,
                   horizontal, [self, &app](double value) {
                       self->horizontal = float(value);
                       app.rebuild = true;
                   });
    std::map<std::string, size_t> order;
    size_t index = 0;
    for (auto& [id, _] : plan.rows)
        order[id] = index++;
    float y = 0;
    for (size_t n = 0; n < visible.size(); ++n) {
        const auto& key = visible[n];
        const auto& row = plan.rows.at(key);
        const auto id = ModalStart + 4 * order.at(key);
        std::string tip;
        auto issue = evaluation.issues.find(key);
        auto cells = describe(plan, row, issue != evaluation.issues.end(), tip);
        if (issue != evaluation.issues.end())
            tip += "\n" + issue->second;
        auto box = Rect{0, y, area.w - 14, stride};
        Widget item{id, PluginManagerList, Kind::Button, box};
        item.accessible_name = tip;
        item.tip = tip;
        item.context_menu = true;
        item.selected = key == selected;
        item.plain = true;
        item.enabled = !busy();
        item.paint = [self, key, cells, x, palette, n, bad = issue != evaluation.issues.end(),
                      on = row.local && row.local->active](auto& p, Rect bounds) {
            auto& b = palette.base;
            const bool selected = self->selected == key;
            p.box(bounds, selected ? palette.selected : n % 2 ? b.panel : b.background);
            const Rect data{bounds.x + check_width, bounds.y, bounds.w - check_width, bounds.h};
            auto content = p.clipped(data);
            for (size_t i = 0; i < cells.size(); ++i) {
                const float w = x[i + 1] - x[i];
                const auto ink = i == 3   ? (bad ? palette.danger : palette.warning)
                                 : i == 2 ? (on ? palette.success : b.secondary)
                                          : b.ink;
                const auto left = data.x + x[i];
                if (i > 0)
                    content.line({left, bounds.y}, {left, bounds.y + bounds.h}, b.edge, .5f);
                content.text({left + 7, bounds.y, w - 11, bounds.h}, ui::design::ellipsize(cells[i], w - 11, 12), ink,
                             12);
            }
        };
        item.on_event = [self, &app, key, n](auto&, Id id, const ui::Event& e) {
            if (e.type == Input::Down)
                self->twice = e.clicks >= 2 ? id : 0;
            if (e.type == Input::Context) {
                self->row_menu(app, id, e.position, key);
                return;
            }
            if (e.type != Input::Action)
                return;
            const bool double_click = std::exchange(self->twice, 0) == id || e.clicks >= 2;
            if ((e.modifiers & ui::Shift) && self->mark_anchor) {
                auto first = std::min(n, *self->mark_anchor),
                     last = std::min(std::max(n, *self->mark_anchor), self->visible.size() - 1);
                for (auto i = first; i <= last; ++i)
                    self->marked.insert(self->visible[i]);
            } else if (e.modifiers & (ui::Command | ui::Control)) {
                if (!self->marked.erase(key))
                    self->marked.insert(key);
            }
            self->mark_anchor = n;
            self->select(key);
            const auto& current = self->plan.rows.at(key);
            if (double_click && current.local && current.local->active && current.local->preferences)
                app.sdk_open_preferences(key);
            else if (double_click)
                self->details(app, key);
            app.rebuild = true;
        };
        app.put(std::move(item));
        checkbox(app, id + 1, PluginManagerList, {0, y, check_width, stride}, marked.contains(key), !busy(),
                 tr("plugins.mark") + " · " + cells[0], [self, key, n, &app] {
                     if (!self->marked.erase(key))
                         self->marked.insert(key);
                     self->mark_anchor = n;
                     self->select(key);
                     app.rebuild = true;
                 });
        y += stride;
    }
    if (visible.empty()) {
        auto msg = tr(plan.rows.empty() ? "plugins.drop_hint" : "plugins.no_results");
        app.label(app.dynamic_id++, PluginManagerList, {8, 10, area.w - 25, std::min(42.f, list_height - 10)}, msg, 13,
                  ui::Align::Center);
    }
    scene.set_vertical_scroll(PluginManagerList, y, scroll, stride);
}
}  // namespace retas::studio
#endif
