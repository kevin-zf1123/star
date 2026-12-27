#include "plugin_store.hpp"
#include "plugin_text.hpp"
#ifndef RETAS_MOBILE
#include <algorithm>
#include <utility>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Kind;
using ui::Widget;
using ui::Rect;
using ui::Align;
Rect center(Rect view, float width, float height) {
    float w = std::min(view.w - 20, width), h = std::min(view.h - 20, height);
    return {view.x + (view.w - w) / 2, view.y + (view.h - h) / 2, w, h};
}
std::string join(const auto& values) {
    std::string text;
    for (auto& value : values) {
        if (!text.empty())
            text += " · ";
        text += value;
    }
    return text;
}
std::string title(const sdk::Change& c) {
    if (auto p = c.plugin())
        return p->title;
    if (c.local)
        return c.local->title;
    if (c.incoming)
        return c.incoming->title.empty() ? c.incoming->source : c.incoming->title;
    return {};
}
std::string state_text(const sdk::Change& c) {
    if (c.removed)
        return tr("plugins.remove");
    if (!c.plugin())
        return "—";
    if (!c.local || c.enabled != c.local->active)
        return tr(c.enabled ? "plugins.will_enable" : "plugins.will_disable");
    return tr(c.enabled ? "plugins.enabled" : "plugins.disabled");
}
std::string operation(const sdk::Change& c) {
    auto name = c.operation();
    return name == "none" ? "" : tr("plugins." + name);
}
std::string diagnostic(std::string message) {
    constexpr std::pair<std::string_view, const char*> translations[]{
        {"Requires ", "plugins.requires"},
        {"Conflicts with ", "plugins.conflicts"},
        {"Dependency cycle: ", "plugins.cycle"},
        {"Select which version to keep", "plugins.version_prompt"},
        {"Unsupported platform: ", "plugins.wrong_platform"},
        {"Plugin does not support ", "plugins.wrong_platform"},
        {"Invalid library or unsupported architecture for ", "plugins.wrong_library"},
        {"Incompatible settings version", "plugins.wrong_settings"},
        {"Invalid setting: ", "plugins.invalid_setting"},
        {"Plugin is not installed", "plugins.not_installed"},
        {"Cannot open ZIP", "plugins.cannot_open"},
        {"Package SHA-256 mismatch", "plugins.digest_error"},
        {"Duplicate selection. Import one version per plugin ID", "plugins.duplicate"},
        {"The selection exceeds the package count or total size limit", "plugins.limit"},
        {"Another manager changed this profile", "plugins.stale"},
        {"Another STAR instance is applying plugin changes. Retry after it finishes.", "plugins.locked"}};
    for (auto [prefix, key] : translations)
        if (message.starts_with(prefix))
            return tr(key) + message.substr(prefix.size());
    return message;
}
void info(App& app, Id parent, Rect box, std::string text, float size = 12) {
    Widget w{app.dynamic_id++, parent, Kind::Label, box, 0, text};
    w.tip = w.accessible_name = text;
    w.font_size = size;
    app.put(std::move(w));
}
void backplate(App& app, Rect area) {
    Widget w{app.dynamic_id++, Dlg, Kind::Canvas, area};
    w.hit_test = [](auto, auto) { return false; };
    w.paint = [&app](auto& p, auto box) {
        auto colors = ui::palette(app.scene().theme());
        auto fill = colors.panel;
        fill.a = .98f;
        p.box(box, fill, 10, colors.edge, 1);
    };
    app.put(std::move(w));
}
}  // namespace
void App::sdk_manager_review(Rect v) {
    auto m = extension_manager;
    const bool permissions = trust_request.has_value();
    m->last_review = permissions ? trust_request->id : "@draft";
    auto r = center(v, permissions ? 600.f : 738.f, permissions ? 414.f : 520.f);
    float w = r.w, h = r.h;
    auto back = [this, m] {
        trust_request.reset();
        m->review = false;
        m->plan.approvals.clear();
        rebuild = true;
    };
    Widget panel{Dlg, 0, Kind::Modal, r, 24};
    panel.radius = ui::design::radius.dialog;
    settings_modal(std::move(panel), SettingsClose, back);
    label(322, Dlg, {21, 10, w - 71, 32}, tr(permissions ? "plugins.approval" : "plugins.review"), 18);
    auto body = PluginManagerReview;
    put({body, Dlg, Kind::Group, {18, 52, w - 28, h - 119}});
    float y = 0;
    auto line = [&](std::string text, float size = 13) {
        for (auto& part : help_lines(text, (w - 56) * 12 / size)) {
            info(*this, body, {4, y, w - 51, 25}, part, size);
            y += 25;
        }
        y += 3;
    };
    if (permissions) {
        auto& item = *trust_request;
        line(item.title + "  " + item.details->release, 16);
        line(item.id, 12);
        line(tr(item.mode == PluginMode::SeparateProcess ? "dialogs.separate_processes_can_still_read_and_write_local"
                                                         : "dialogs.this_extension_can_access_editor_memory_a_crash"));
        line(tr(opts.settings.empty() ? "plugins.once" : "plugins.remember"));
        line(tr("sdk.grants"), 14);
        std::string group;
        for (const auto& grant : sdk::grant_names(item.capabilities)) {
            if (!group.empty() && group.size() + grant.size() > size_t(std::max(28.f, (w - 60) / 7.f))) {
                line(group, 12);
                group.clear();
            }
            if (!group.empty())
                group += "  ·  ";
            group += grant;
        }
        if (!group.empty())
            line(group, 12);
        line("SHA-256  " + item.fingerprint, 11);
        if (!item.details->hint.empty())
            line(item.details->hint, 12);
    } else {
        auto checked = m->plan.evaluate();
        line(tr("plugins.review_hint"));
        if (m->path_changed) {
            line(tr("plugins.path_pending"));
            line(utf8(m->plan.directory));
            for (auto& current : plugins.entries())
                if (current.active)
                    line(current.title + "  ·  " + tr("plugins.will_disable"));
        }
        for (const auto& [id, row] : m->plan.rows) {
            if (!row.changed() && !row.skip && !row.use_local && !checked.issues.contains(id))
                continue;
            std::string status = operation(row);
            if (row.plugin() && !row.skip) {
                if (row.local && row.incoming && row.incoming->package && !row.use_local)
                    status += "  " + row.local->details->release + " →";
                status += "  " + row.plugin()->details->release;
                status += "  ·  " + state_text(row);
                if (row.enabled)
                    status +=
                        "  ·  " + tr(row.mode == PluginMode::TrustedInProcess ? "plugins.trusted" : "plugins.isolated");
                if (row.incoming && row.incoming->restore && !row.use_local)
                    status += "  ·  " + tr(!row.restore_settings    ? "plugins.keep_settings"
                                           : row.incoming->settings ? "plugins.restore_settings"
                                                                    : "plugins.defaults");
            }
            line(title(row) + "  ·  " + status, 14);
            if (row.tags != row.saved_tags && !row.removed)
                line(tr("plugins.tags") + "  " + join(row.labels()));
            if (row.removed && row.local && row.local->archive_id.empty())
                line(tr("plugins.keep_loose"));
            if (auto issue = checked.issues.find(id); issue != checked.issues.end())
                line(diagnostic(issue->second));
            if (row.incoming && !row.skip && !row.use_local && row.plugin() && !row.plugin()->details->hint.empty())
                line(row.plugin()->details->hint);
        }
    }
    scene().set_vertical_scroll(body, y, m->review_scroll, 36);
    button(326, Dlg, {w - 302, h - 51, 114, 33}, tr("dialogs.back"), back);
    auto action = permissions
                      ? (trust_request->mode == PluginMode::TrustedInProcess ? "dialogs.trust_enable" : "plugins.allow")
                      : "xsheet.apply";
    button(
        327, Dlg, {w - 180, h - 51, 161, 33}, tr(action),
        [this, m] {
            if (trust_request) {
                m->plan.approve(*trust_request);
                trust_request.reset();
            }
            m->review_scroll = 0;
            sdk_manager_apply();
        },
        true);
}
void App::extension_panel(Rect v) {
    if (!extension_manager) {
        try {
            extension_manager = std::make_shared<ExtensionManager>(*this);
        } catch (const std::exception& e) {
            modal_plugins = false;
            rebuild = true;
            message(e.what());
            return;
        }
    }
    auto m = extension_manager;
    if (trust_request || m->review) {
        sdk_manager_review(v);
        return;
    }
    using Page = ExtensionManager::Page;
    const bool busy = m->busy();
    auto& plan = m->plan;
    if (m->page == Page::Filters) {
        m->filter_panel(*this, center(v, 650, 459));
        return;
    }
    if (m->page == Page::Tags) {
        m->tag_panel(*this, center(v, 514, 408));
        return;
    }
    auto close = [this, m] { m->dismiss(*this); };
    auto panel = [&](Rect r, std::string title) {
        Widget box{Dlg, 0, Kind::Modal, r, 20};
        box.radius = ui::design::radius.dialog;
        settings_modal(std::move(box), SettingsClose, close, {r.w - 43, 8, 32, 32});
        label(310, Dlg, {16, 8, r.w - 65, 33}, std::move(title), ui::design::type.title.size);
    };
    if (m->page == Page::Discard) {
        auto r = center(v, 461, 163);
        panel(r, tr("plugins.discard_title"));
        info(*this, Dlg, {16, 52, r.w - 32, 32}, tr("plugins.discard_message"), 13);
        button(PluginManagerContinue, Dlg, {r.w - 284, r.h - 49, 131, 32}, tr("plugins.keep_editing"), close, true);
        button(PluginManagerDiscard, Dlg, {r.w - 145, r.h - 49, 130, 32}, tr("plugins.discard"),
               [this] { sdk_manager_close(); });
        return;
    }
    if (m->page == Page::Details) {
        auto r = center(v, 570, 562);
        panel(r, tr("plugins.details"));
        auto area = Rect{13, 49, r.w - 26, r.h - 108};
        backplate(*this, area);
        m->detail_panel(*this, area);
        button(PluginManagerDetailsBack, Dlg, {r.w - 125, r.h - 46, 110, 31}, tr("dialogs.back"), close, true);
        return;
    }
    if (m->page == Page::Folder) {
        auto r = center(v, 612, 214);
        panel(r, tr("plugins.folder"));
        float y = 2;
        put({PluginManagerDetails, Dlg, Kind::Group, {14, 50, r.w - 28, r.h - 112}});
        const auto path = plan.directory.empty() ? tr("dialogs.no_extension_folder_selected") : utf8(plan.directory);
        for (auto& part : help_lines(path, r.w - 64)) {
            info(*this, PluginManagerDetails, {5, y, r.w - 53, 23}, part, 13);
            y += 22;
        }
        scene().set_vertical_scroll(PluginManagerDetails, y, m->details_scroll, 25);
        button(
            311, Dlg, {15, r.h - 49, 149, 32}, tr("dialogs.choose_folder"), [this] { choose_plugins(); }, false,
            !busy && !m->pending());
        button(PluginManagerCloseFolder, Dlg, {r.w - 125, r.h - 49, 110, 32}, tr("dialogs.back"), close, true);
        return;
    }
    auto pick = [this, m] {
        if (dialog || m->busy())
            return;
        dialog = true;
        window->open_files([this, m](std::vector<ui::PickedPhoto> files) {
            dialog = false;
            if (extension_manager == m)
                sdk_manager_import(std::move(files));
        });
    };
    if (m->page == Page::Backups) {
        auto r = center(v, 470, 274);
        panel(r, tr("plugins.config"));
        bool single = plan.rows.contains(m->selected) && plan.rows.at(m->selected).local;
        auto action = [&](Id id, float top, const char* name, auto fn, bool enabled = true) {
            button(
                id, Dlg, {17, top, r.w - 34, 32}, tr(name),
                [this, m, fn] {
                    m->page = Page::List;
                    rebuild = true;
                    fn();
                },
                false, enabled);
        };
        action(PluginManagerConfigOne, 53, "plugins.config_one", [this] { sdk_manager_backup(true, false); }, single);
        action(
            PluginManagerConfigAll, 93, "plugins.config_all", [this] { sdk_manager_backup(true, true); },
            !plan.rows.empty());
        action(PluginManagerRestore, 133, "plugins.restore_settings_file", pick);
        action(PluginManagerBackupOne, 173, "plugins.full_one", [this] { sdk_manager_backup(false, false); }, single);
        button(PluginManagerDetailsBack, Dlg, {r.w - 128, r.h - 49, 111, 32}, tr("dialogs.back"), close, true);
        return;
    }
    auto bounds = center(v, 976, 562);
    auto w = bounds.w, h = bounds.h;
    panel(bounds, tr("dialogs.extensions"));
    const bool narrow = w < 710;
    const float margin = 14;
    auto evaluation = plan.evaluate();
    if (!m->filter.dependency.empty() &&
        (!plan.rows.contains(m->filter.dependency) || plan.dependents(m->filter.dependency, false).empty()))
        m->filter.dependency.clear();
    m->visible = plan.list(m->filter);
    const auto& shown = m->visible;
    if (!m->selected.empty() && std::ranges::find(shown, m->selected) == shown.end())
        m->select({});
    if (!m->marked.empty()) {
        std::set<std::string> shown_ids(shown.begin(), shown.end());
        std::erase_if(m->marked, [&](auto& id) { return !shown_ids.contains(id); });
    }
    const auto edits = std::ranges::count_if(plan.rows, [](const auto& entry) { return entry.second.changed(); });
    const bool installed =
        !m->pending() && std::ranges::any_of(plan.rows, [](auto& pair) { return pair.second.local.has_value(); });
    button(
        PluginManagerFolder, Dlg, {w - 280, 10, 137, 28}, tr("plugins.folder"),
        [this, m] {
            m->page = Page::Folder;
            m->details_scroll = 0;
            m->last_details.clear();
            rebuild = true;
        },
        false, !busy);
    button(
        319, Dlg, {w - 136, 10, 85, 28}, tr("dialogs.rescan"), [this, m] { sdk_plugin_directory(m->plan.directory); },
        false, !m->pending() && !busy && !plan.directory.empty(), tr("dialogs.rescanning_unloads_active_extensions"));
    button(
        PluginManagerFilter, Dlg, {margin, 49, 91, 29}, tr("plugins.filters"),
        [this, m] {
            m->editing = m->filter;
            m->filter_scroll = {};
            m->page = Page::Filters;
            rebuild = true;
        },
        m->filter.active(), !busy);
    button(
        PluginManagerReset, Dlg, {margin + 98, 49, 106, 29}, tr("plugins.reset"),
        [this, m] {
            m->filter.clear();
            m->mark_anchor.reset();
            m->reveal = true;
            rebuild = true;
        },
        false, !busy && m->filter.active());
    const auto many = std::ranges::count_if(plan.rows, [](auto& pair) {
                          return pair.second.incoming && pair.second.incoming->restore;
                      }) > 1;
    float right = w - margin;
    if (many) {
        const bool some = std::ranges::any_of(plan.rows, [&](auto& pair) {
            return pair.second.incoming && pair.second.incoming->restore && m->marked.contains(pair.first) &&
                   !pair.second.skip;
        });
        right -= narrow ? 149 : 184;
        button(
            PluginManagerSelectedRestore, Dlg, {right, 49, w - margin - right, 29}, tr("plugins.only_selected"),
            [this, m] {
                for (auto& [key, row] : m->plan.rows)
                    if (row.incoming && row.incoming->restore && !row.skip && !m->marked.contains(key))
                        m->plan.choose(key, sdk::Replacement::Skip);
                m->notice = tr("plugins.selection_staged");
                rebuild = true;
            },
            false, !busy && some, tr("plugins.only_hint"));
    } else if (!m->marked.empty()) {
        right -= 113;
        button(
            PluginManagerDeselect, Dlg, {right, 49, 113, 29}, tr("backup.clear"),
            [this, m] {
                m->marked.clear();
                m->mark_anchor.reset();
                rebuild = true;
            },
            false, !busy);
    }
    auto summary = std::to_string(shown.size()) + " / " + std::to_string(plan.rows.size());
    if (!m->filter.dependency.empty() && plan.rows.contains(m->filter.dependency))
        summary += "    " + tr("plugins.dependencies") + "  " + title(plan.rows.at(m->filter.dependency)) + " " +
                   tr("plugins.including");
    if (!m->marked.empty())
        summary += "    " + tr("plugins.selected") + std::to_string(m->marked.size());
    info(*this, Dlg, {margin + 216, 49, std::max(30.f, right - margin - 222), 28}, summary, 13);
    const auto current = plan.rows.find(m->selected);
    const auto* row = current == plan.rows.end() ? nullptr : &current->second;
    const bool selected = row != nullptr, batch = !m->marked.empty();
    const bool editable =
        batch ? std::ranges::any_of(m->marked,
                                    [&](auto& key) { return plan.rows.contains(key) && plan.rows.at(key).editable(); })
              : selected && row->editable();
    const bool can_remove =
        batch ? std::ranges::any_of(m->marked,
                                    [&](auto& key) { return plan.rows.contains(key) && plan.rows.at(key).removable(); })
              : selected && row->removable();
    const bool can_configure = selected && row->local && row->local->active && row->local->preferences;
    const bool can_undo = selected && (row->changed() || row->incoming);
    struct Action {
        Id id;
        const char* caption;
        std::function<void()> task;
        bool enabled;
        bool primary{};
    };
    std::vector<Action> controls;
    controls.push_back({PluginManagerImport, "plugins.install_zip", pick, true});
    if (batch) {
        controls.push_back(
            {PluginManagerEnable, "plugins.enable_all", [this, m] { m->toggle(*this, true); }, editable});
        controls.push_back(
            {PluginManagerDisable, "plugins.disable_all", [this, m] { m->toggle(*this, false); }, editable});
    } else {
        bool turn_on = !row || !row->enabled;
        controls.push_back({PluginManagerEnable, turn_on ? "plugins.enable" : "plugins.disable",
                            [this, m, turn_on] { m->toggle(*this, turn_on); }, editable});
    }
    controls.push_back({PluginManagerRemove, !batch && row && row->incoming ? "plugins.withdraw" : "plugins.remove",
                        [this, m] { m->remove(*this); }, can_remove});
    controls.push_back({PluginManagerSettings, "plugins.open_settings",
                        [this, m] { sdk_open_preferences(m->selected); }, can_configure});
    controls.push_back(
        {PluginManagerApply, "plugins.apply", [this, m] { m->permissions(*this); }, m->pending(), m->pending()});
    if (can_undo)
        controls.push_back({PluginManagerUndo, "plugins.undo",
                            [this, m] {
                                m->plan.cancel_change(m->selected);
                                m->marked.erase(m->selected);
                                m->notice.clear();
                                rebuild = true;
                            },
                            true});
    if (!plugins.controls().empty())
        controls.push_back({321, "dialogs.controls_2",
                            [this] {
                                modal_controls = true;
                                control_start = 0;
                                rebuild = true;
                            },
                            !m->pending()});
    std::vector<Action> maintenance{
        {PluginManagerBackupAll, "plugins.full_all", [this] { sdk_manager_backup(false, true); }, installed},
        {PluginManagerRestore, "plugins.restore_file", pick, true},
        {PluginManagerVerify, "plugins.verify", [this, m] { m->verify(*this); }, installed},
        {PluginManagerBackup, "plugins.config",
         [this, m] {
             m->page = Page::Backups;
             rebuild = true;
         },
         !m->pending()},
        {PluginManagerTags, "plugins.edit_tags", [this, m] { m->tag_page(*this); }, selected && row->editable()},
        {PluginManagerDetailOpen, "plugins.details", [this, m] { m->details(*this, m->selected); }, selected}};
    const float pitch = narrow ? 31 : 36;
    const float area_width = w - 2 * margin - 13;
    auto flow = [&](auto& buttons, float y, bool draw) {
        float x = 0;
        for (auto& item : buttons) {
            auto text = tr(item.caption);
            auto width =
                std::clamp(ui::design::label_width(text, 13) + (narrow ? 18 : 24), narrow ? 57.f : 68.f, area_width);
            if (x > 0 && x + width > area_width) {
                y += pitch;
                x = 0;
            }
            if (draw)
                button(item.id, PluginManagerActions, {x, y, width, pitch - 5}, text, item.task, item.primary,
                       !busy && item.enabled);
            x += width + 6;
        }
        return y + pitch;
    };
    const auto button_height = flow(maintenance, flow(controls, 0, false), false);
    const auto list_top = 87.f;
    // Leave space for a header, two selectable rows and lateral scrolling.
    // On short windows the action strip can scroll independently.
    auto available = std::max(pitch, std::floor((h - 43 - list_top - 10 - 109) / pitch) * pitch);
    auto visible_height = std::min(button_height, available);
    const auto toolbar = h - 43 - visible_height;
    m->table(*this, {margin, list_top, w - 2 * margin, toolbar - list_top - 10}, evaluation);
    put({PluginManagerActions, Dlg, Kind::Group, {margin, toolbar, w - 2 * margin, visible_height}});
    flow(maintenance, flow(controls, 0, true), true);
    scene().set_vertical_scroll(PluginManagerActions, button_height, m->actions_scroll, pitch);
    std::string message =
        busy ? m->notice
        : !evaluation.issues.empty()
            ? tr("plugins.problems") + std::to_string(evaluation.issues.size()) + "   " + tr("plugins.resolve")
        : m->pending() ? tr("plugins.pending") + "  " + std::to_string(edits) + "   " +
                             (m->path_changed ? tr("plugins.path_pending") : tr("plugins.pending_hint"))
                       : m->notice;
    if (!busy && !m->notice.empty() && m->notice != tr("plugins.preview") && m->notice != tr("plugins.pending_hint") &&
        evaluation.issues.empty())
        message = m->notice;
    if (message.empty() && plan.rows.empty())
        message = tr("plugins.no_auto");
    Widget status{PluginManagerNotice,           Dlg, Kind::Label,
                  {margin, h - 41, w - 143, 30}, 0,   ui::design::ellipsize(diagnostic(message), w - 148, 12)};
    status.accessible_name = status.tip = diagnostic(message);
    status.font_size = 12;
    put(std::move(status));
    button(320, Dlg, {w - 117, h - 42, 103, 30}, tr("plugins.close"), close, false, !busy);
}
void App::ExtensionManager::detail_panel(App& app, Rect area) {
    const auto self = app.extension_manager;
    const auto body = PluginManagerDetails;
    const auto width = area.w - 33;
    const float half = (width - 6) * .5f;
    app.put({body, Dlg, Kind::Group, {area.x + 7, area.y + 6, area.w - 10, area.h - 12}});
    auto found = plan.rows.find(selected);
    if (found == plan.rows.end()) {
        float y = 12;
        for (auto& part : help_lines(tr("plugins.start"), width - 8)) {
            info(app, body, {7, y, width, 22}, part, 13);
            y += 23;
        }
        return;
    }
    last_details = selected;
    const auto id = selected;
    const auto& row = found->second;
    auto* plugin = row.plugin();
    if (!plugin && row.local)
        plugin = &*row.local;
    const bool ready = !busy();
    float y = 4;
    auto line = [&](const std::string& text, float size = 12) {
        for (auto& part : help_lines(text, (width - 2) * 12 / size)) {
            info(app, body, {6, y, width, size + 10}, part, size);
            y += size + 9;
        }
        y += 3;
    };
    auto select_row = [&app, self](const std::string& key) {
        self->select(key);
        app.rebuild = true;
    };
    auto decision = [&app, self, id](sdk::Replacement action) {
        self->plan.choose(id, action);
        self->select(id);
        app.rebuild = true;
    };
    line(title(row), 16);
    if (!id.starts_with("@"))
        line(id);
    bool version_choice = row.incoming && row.local && row.incoming->package;
    if (version_choice)
        line(tr("plugins.installed") + row.local->details->release + "    →    " + tr("plugins.package") +
                 row.incoming->version,
             13);
    else if (plugin)
        line(tr("plugins.version") + "  " + plugin->details->release + "   ·   " + state_text(row), 13);
    if (row.incoming) {
        auto& incoming = *row.incoming;
        if (!incoming.source.empty() && incoming.source != title(row))
            line(incoming.source);
        if (incoming.restore)
            line(tr(incoming.configuration ? "plugins.config_snapshot" : "plugins.full_snapshot") + "   ·   " +
                 tr(incoming.enabled ? "plugins.enabled" : "plugins.disabled"));
    }
    auto status = plan.evaluate();
    if (auto issue = status.issues.find(id); issue != status.issues.end()) {
        line(tr("plugins.attention") + "  ·  " + diagnostic(issue->second), 13);
        if (row.incoming && !row.incoming->error.empty())
            line(tr("plugins.skip_hint"));
        if (row.enabled && row.editable()) {
            app.button(
                app.dynamic_id++, body, {6, y, width, 29}, tr("plugins.restore_off"),
                [&app, self, id] {
                    self->plan.toggle(id, false);
                    app.rebuild = true;
                },
                false, ready);
            y += 35;
        }
    }
    if (row.incoming && !row.removed) {
        auto& incoming = *row.incoming;
        if (incoming.error.empty() && (version_choice || row.skip || row.use_local)) {
            app.button(
                PluginManagerUse, body, {6, y, width, 29},
                tr(incoming.configuration ? "plugins.use_config"
                   : incoming.restore     ? "plugins.use_backup"
                                          : "plugins.use_package"),
                [decision] { decision(sdk::Replacement::UsePackage); },
                !row.choose_version && !row.use_local && !row.skip, ready);
            y += 35;
        }
        if (row.local) {
            app.button(
                PluginManagerKeep, body, {6, y, half, 29}, tr("plugins.keep_off"),
                [decision] { decision(sdk::Replacement::KeepDisabled); }, row.use_local, ready);
        }
        app.button(
            PluginManagerSkip, body, {row.local ? 12 + half : 6, y, row.local ? half : width, 29}, tr("plugins.skip"),
            [decision] { decision(sdk::Replacement::Skip); }, row.skip, ready);
        y += 35;
        if (incoming.restore && incoming.error.empty() && !row.use_local && !row.skip && !row.choose_version) {
            app.button(
                PluginManagerRestoreSettings, body, {6, y, width, 29},
                std::string(row.restore_settings ? "✓  " : "□  ") +
                    tr(incoming.settings ? "plugins.restore_settings" : "plugins.defaults"),
                [&app, self, id] {
                    auto& change = self->plan.rows.at(id);
                    change.restore_values(!change.restore_settings);
                    app.rebuild = true;
                },
                row.restore_settings, ready);
            y += 35;
        }
    }
    if (row.changed() || row.incoming) {
        app.button(
            PluginManagerUndo, body, {6, y, width, 29}, tr("plugins.undo"),
            [&app, self, id] {
                self->plan.cancel_change(id);
                self->marked.erase(id);
                self->select(id);
                if (!self->plan.rows.contains(id))
                    self->page = Page::List;
                app.rebuild = true;
            },
            false, ready);
        y += 38;
    }
    if (plugin) {
        auto& spec = *plugin->details;
        if (!spec.hint.empty())
            line(spec.hint);
        if (!spec.description.empty())
            line(spec.description);
        if (!spec.authors.empty())
            line(tr("plugins.author") + "   " + join(spec.authors));
        if (!row.labels().empty())
            line(tr("plugins.tags") + "   " + join(row.labels()));
        if (!spec.platforms.empty())
            line(tr("plugins.platforms") + "   " + join(spec.platforms));
        if (row.editable()) {
            app.button(
                PluginManagerBatch, body, {6, y, half, 30}, tr(row.enabled ? "dialogs.disable" : "plugins.enable"),
                [&app, self, id] {
                    self->plan.toggle(id, !self->plan.rows.at(id).enabled);
                    self->notice = tr("plugins.preview");
                    app.rebuild = true;
                },
                row.enabled, ready);
            app.dropdown(
                PluginManagerTrust, body, {12 + half, y, half, 30}, {tr("plugins.isolated"), tr("plugins.trusted")},
                row.mode == PluginMode::SeparateProcess ? 0 : 1,
                [&app, self, id](size_t mode) {
                    auto& change = self->plan.rows.at(id);
                    change.mode = mode ? PluginMode::TrustedInProcess : PluginMode::SeparateProcess;
                    self->notice = tr("plugins.review_needed") + id;
                    app.rebuild = true;
                },
                false, ready && row.enabled);
            y += 38;
        }
        if (row.local && !row.removed) {
            app.button(
                PluginManagerConfigOne, body, {6, y, half, 29}, tr("plugins.config_one"),
                [&app] { app.sdk_manager_backup(true, false); }, false, ready && !pending());
            app.button(
                PluginManagerBackupOne, body, {12 + half, y, half, 29}, tr("plugins.full_one"),
                [&app] { app.sdk_manager_backup(false, false); }, false, ready && !pending());
            y += 35;
            app.button(
                PluginManagerRemove, body, {6, y, width, 29}, tr("plugins.remove"),
                [&app, self, id] {
                    self->plan.remove(id);
                    self->page = Page::List;
                    self->select(id);
                    self->notice = tr("plugins.removal");
                    app.rebuild = true;
                },
                false, ready && !row.incoming);
            y += 38;
        }
        auto link = [&](const std::string& key, std::string text) {
            if (plan.rows.contains(key)) {
                app.button(
                    app.dynamic_id++, body, {6, y, width, 27}, text, [select_row, key] { select_row(key); }, false,
                    ready, key);
                y += 31;
            } else
                line(text);
        };
        auto users = plan.dependents(id, false);
        if (!spec.requirements.empty() || !users.empty()) {
            line(tr("plugins.dependencies"), 14);
            for (auto& dep : spec.requirements) {
                auto entry = plan.rows.find(dep.plugin);
                auto* target = entry == plan.rows.end() ? nullptr : entry->second.plugin();
                auto state = !target                 ? "plugins.missing"
                             : !dep.accepts(*target) ? "plugins.incompatible"
                             : entry->second.enabled ? "plugins.enabled"
                                                     : "plugins.disabled";
                line(tr(dep.optional ? "plugins.optional" : "plugins.required") + "  ·  " + tr(state));
                link(dep.plugin, "→  " + dep.plugin);
                if (!dep.ranges.empty() || !dep.service.empty())
                    line(dep.label());
            }
            if (!users.empty()) {
                line(tr("plugins.used_by"), 13);
                for (auto& user : users)
                    link(user, "←  " + user);
                app.button(
                    PluginManagerRelated, body, {6, y, width, 29},
                    tr(filter.dependency == id ? "plugins.show_all" : "plugins.related"),
                    [&app, self, id] {
                        bool reset = self->filter.dependency == id;
                        self->filter.clear();
                        self->reveal = true;
                        if (!reset)
                            self->filter.dependency = id;
                        self->page = Page::List;
                        app.rebuild = true;
                    },
                    filter.dependency == id, ready);
                y += 36;
            }
        }
        for (auto& [key, c] : plan.rows)
            if (c.plugin() && sdk::conflicts(*plugin, *c.plugin()))
                link(key, tr("plugins.conflict") + "   " + key);
        for (auto& key : spec.conflicts)
            if (!plan.rows.contains(key))
                line(tr("plugins.conflict") + "   " + key);
        auto names = sdk::grant_names(plugin->capabilities);
        if (!names.empty()) {
            line(tr("sdk.grants"), 14);
            line(join(names));
        }
        line(tr(plugin->archive_id.empty() ? "plugins.loose" : "plugins.archived"));
    }
    app.scene().set_vertical_scroll(body, y + 8, details_scroll, 34);
}
}  // namespace retas::studio
#endif
