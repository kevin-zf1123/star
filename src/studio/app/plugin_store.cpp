#include "plugin_store.hpp"
#ifndef RETAS_MOBILE
#include <algorithm>
#include <chrono>
#include <utility>

namespace retas::studio {
namespace {
fs::path target(const App& app) {
    if (!app.plugins.directory().empty())
        return app.plugins.directory();
    if (!app.opts.plugins.empty())
        return app.opts.plugins;
    return app.opts.settings.empty() ? fs::path{} : fs::absolute(app.opts.settings).parent_path() / "plugins";
}
sdk::Profile plugin_profile(const App& app) {
    if (app.settings_error || app.opts.settings.empty()) {
        sdk::Profile session;
        session.tags = app.session_plugin_tags;
        return session;
    }
    return sdk::read_profile(app.opts.settings);
}
bool done(auto& task) {
    return task.valid() && task.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}
}  // namespace
App::ExtensionManager::ExtensionManager(App& app)
    : plan(app.plugins, plugin_profile(app), target(app), app.opts.discovered_plugins) {
    notice =
        plan.previous.issue.empty() ? app.plugin_scan_error : tr("settings.read_only") + "  " + plan.previous.issue;
}
void App::sdk_start_plugins() {
    plugins.configure(preferences_.plugin_preferences);
    sdk::Profile prefs;
    try {
        prefs = plugin_profile(*this);
    } catch (const std::exception& ex) {
        plugin_scan_error = ex.what();
    }
    if (!prefs.issue.empty())
        plugin_scan_error = tr("settings.read_only") + "  " + prefs.issue;
    const bool picked = !opts.plugins.empty() && !opts.discovered_plugins;
    if (!picked && !prefs.directory.empty()) {
        std::error_code ec;
        if (fs::is_directory(fs::symlink_status(prefs.directory, ec))) {
            opts.plugins = prefs.directory;
            opts.discovered_plugins = false;
        } else {
            plugin_scan_error = tr("sdk.scan_error") + utf8(prefs.directory);
            // Missing custom directories do not transfer authorization to a fallback.
            prefs.enabled.clear();
        }
    }
    if (opts.plugins.empty()) {
        auto automatic = target(*this);
        std::error_code ec;
        if (!automatic.empty() && fs::is_directory(fs::symlink_status(automatic, ec)))
            opts.plugins = automatic;
#if defined(_WIN32)
        // Portable distributions can include manager packages. An existing
        // personal plugin directory or an explicit choice takes precedence.
        else if (auto bundled = opts.worker.parent_path() / "plugins";
                 !opts.worker.empty() && fs::is_directory(fs::symlink_status(bundled, ec))) {
            opts.plugins = std::move(bundled);
            opts.discovered_plugins = true;
        }
#endif
    }
    if (opts.plugins.empty()) {
        if (!opts.activate.empty())
            throw std::invalid_argument("Specify --plugins for extension activation");
        return;
    }
    try {
        if (opts.discovered_plugins) {
            const auto type = fs::symlink_status(opts.plugins).type();
            if (type == fs::file_type::not_found && opts.activate.empty())
                return;
            if (type != fs::file_type::directory)
                throw std::invalid_argument("Invalid sibling plugin directory");
        }
        plugins.scan(opts.plugins);
    } catch (const std::exception& ex) {
        if (picked || !opts.activate.empty())
            throw;
        plugin_scan_error = tr("sdk.scan_error") + ex.what();
        return;
    }
    if (!opts.activate.empty()) {
        auto entries = plugins.entries();
        auto found = std::ranges::find(entries, opts.activate, &PluginInfo::id);
        if (found == entries.end())
            throw std::invalid_argument("Unknown plugin");
        plugins.enable(opts.activate, found->abi == RETAS_ABI_V1 ? 7u : opts.plugin_grants,
                       opts.trusted_plugin ? PluginMode::TrustedInProcess : PluginMode::SeparateProcess);
    } else {
        auto skipped = sdk::restore_enabled(plugins, prefs, opts.discovered_plugins);
        if (!skipped.empty())
            plugin_scan_error = tr("plugins.review_needed") + skipped;
    }
}
void App::ExtensionManager::select(const std::string& id) {
    selected = id;
    details_scroll = 0;
    last_details.clear();
}
void App::ExtensionManager::visible_scroll(App& app) {
    if (!app.window)
        return;
    auto& scene = app.scene();
    if (scene.contains(PluginManagerList)) {
        scroll = scene.scroll_y(PluginManagerList);
        auto first = size_t(std::max(0.f, scroll) / row_height);
        first_visible = first < visible.size() ? visible[first] : "";
        first_offset = scroll - float(first) * row_height;
    }
    constexpr ui::Id choices[]{PluginManagerIncludeTags, PluginManagerIncludeAuthors, PluginManagerExcludeTags,
                               PluginManagerExcludeAuthors};
    for (size_t i = 0; i < 4; ++i)
        if (scene.contains(choices[i]))
            filter_scroll[i] = scene.scroll_y(choices[i]);
    if (scene.contains(PluginManagerActions))
        actions_scroll = scene.scroll_y(PluginManagerActions);
    if (scene.contains(PluginManagerReview) && last_review == (app.trust_request ? app.trust_request->id : "@draft"))
        review_scroll = scene.scroll_y(PluginManagerReview);
    if (scene.contains(PluginManagerDetails) && last_details == selected)
        details_scroll = scene.scroll_y(PluginManagerDetails);
}
void App::ExtensionManager::dismiss(App& app) {
    if (busy() || app.dialog)
        return;
    app.rebuild = true;
    if (review || app.trust_request) {
        review = false;
        app.trust_request.reset();
        plan.approvals.clear();
        return;
    }
    if (page != Page::List) {
        page = Page::List;
        return;
    }
    if (pending()) {
        page = Page::Discard;
        return;
    }
    app.sdk_manager_close();
}
void App::ExtensionManager::details(App& app, const std::string& key) {
    select(key);
    page = Page::Details;
    app.rebuild = true;
}
void App::ExtensionManager::family(App& app, const std::string& id) {
    filter.clear();
    filter.dependency = id;
    select(id);
    page = Page::List;
    reveal = true;
    app.rebuild = true;
}
void App::ExtensionManager::tag_page(App& app) {
    if (!plan.rows.contains(selected))
        return;
    auto& entry = plan.rows.at(selected);
    if (!entry.plugin() || entry.skip || entry.use_local)
        return;
    editing_tags = entry.tags;
    tag_text.clear();
    focus_tag = true;
    details_scroll = 0;
    last_details.clear();
    page = Page::Tags;
    app.rebuild = true;
}
void App::ExtensionManager::toggle(App& app, bool on) {
    if (marked.empty()) {
        if (plan.rows.contains(selected))
            plan.toggle(selected, on);
    } else
        for (auto& id : marked)
            if (plan.rows.contains(id))
                plan.toggle(id, on);
    notice = tr("plugins.pending_hint");
    app.rebuild = true;
}
void App::ExtensionManager::remove(App& app) {
    auto chosen = marked;
    if (chosen.empty() && plan.rows.contains(selected))
        chosen.insert(selected);
    for (auto& id : chosen) {
        auto pos = plan.rows.find(id);
        if (pos == plan.rows.end() || !pos->second.removable())
            continue;
        // Withdrawing a pending import must never uninstall the local copy.
        if (pos->second.incoming)
            plan.cancel_change(id);
        else
            plan.remove(id);
    }
    marked.clear();
    mark_anchor.reset();
    page = Page::List;
    notice = tr("plugins.removal");
    app.rebuild = true;
}
void App::ExtensionManager::verify(App& app) {
    if (busy() || pending())
        return;
    std::vector<PluginInfo> installed;
    for (auto& [_, change] : plan.rows)
        if (change.local)
            installed.push_back(*change.local);
    checking = true;
    notice = tr("plugins.verifying");
    writing = std::async(std::launch::async, [items = std::move(installed)]() {
        for (auto& entry : items)
            try {
                (void)sdk::installed_package(entry);
            } catch (const std::exception& ex) {
                throw std::runtime_error(entry.title + " · " + ex.what());
            }
    });
    app.rebuild = true;
}
void App::ExtensionManager::permissions(App& app) {
    auto issues = plan.evaluate().issues;
    if (!issues.empty()) {
        details(app, issues.begin()->first);
        notice = issues.begin()->second;
    } else {
        page = Page::List;
        review = true;
        review_scroll = 0;
        last_review.clear();
    }
    app.rebuild = true;
}
bool App::ExtensionManager::key(App& app, const ui::Event& event) {
    auto& scene = app.scene();
    if (scene.modal() != Dlg || scene.popup() || event.type != ui::Input::KeyDown || app.dialog || busy())
        return false;
    using ui::Key;
    auto invoke = [&](ui::Id id) {
        if (!scene.contains(id) || !scene.get(id).enabled)
            return false;
        auto fn = scene.get(id).on_event;
        if (!fn)
            return false;
        fn(scene, id, {ui::Input::Action});
        return true;
    };
    if (event.key == Key::Escape) {
        dismiss(app);
        return true;
    }
    if (review || app.trust_request)
        return false;
    if (page == Page::Filters && event.key == Key::Return)
        return invoke(PluginManagerFilterOK);
    if (page == Page::Tags && event.key == Key::Return && scene.focused() == PluginManagerTagEntry)
        return invoke(PluginManagerTagAdd);
    if (page != Page::List)
        return false;
    if (!event.repeat && (event.modifiers & (ui::Command | ui::Control)) && event.key == Key('F'))
        return invoke(PluginManagerFilter);
    if (visible.empty())
        return false;
    if (!event.repeat && (event.modifiers & (ui::Command | ui::Control)) && event.key == Key('A'))
        return invoke(PluginManagerCheckAll);
    auto found = std::ranges::find(visible, selected);
    if (found == visible.end()) {
        if (event.key != Key::Down && event.key != Key::Up && event.key != Key::Home && event.key != Key::End)
            return false;
        select(event.key == Key::Up || event.key == Key::End ? visible.back() : visible.front());
        reveal = app.rebuild = true;
        return true;
    }
    auto index = std::distance(visible.begin(), found);
    if (event.key == Key::Up || event.key == Key::Down || event.key == Key::Home || event.key == Key::End) {
        if (event.key == Key::Home)
            index = 0;
        else if (event.key == Key::End)
            index = std::ssize(visible) - 1;
        else
            index = std::clamp<decltype(index)>(index + (event.key == Key::Up ? -1 : 1), 0, std::ssize(visible) - 1);
        select(visible[size_t(index)]);
        reveal = true;
        app.rebuild = true;
        return true;
    }
    if (event.repeat)
        return false;
    if (event.key == Key::Return)
        return invoke(PluginManagerSettings) || invoke(PluginManagerDetailOpen);
    if (event.key == Key::Space) {
        if (!marked.erase(selected))
            marked.insert(selected);
        app.rebuild = true;
        return true;
    }
    if (event.key == Key::Delete || event.key == Key::Backspace)
        return invoke(PluginManagerRemove);
    return false;
}
void App::sdk_manager_close() {
    if (extension_manager && extension_manager->busy())
        return;
    modal_plugins = false;
    trust_request.reset();
    extension_manager.reset();
    rebuild = true;
}
void App::sdk_manager_update() {
    auto m = extension_manager;
    if (!m)
        return;
    if (!modal_plugins) {
        if (m->suspended)
            return;
        extension_manager.reset();
        return;
    }
    try {
        if (done(m->reading)) {
            m->plan = m->reading.get();
            m->filter.clear();
            m->page = ExtensionManager::Page::List;
            m->reveal = true;
            m->mark_anchor.reset();
            m->marked.clear();
            m->notice = tr("plugins.preview");
            auto issues = m->plan.evaluate().issues;
            if (!issues.empty())
                m->select(issues.begin()->first);
            else
                for (auto& [key, row] : m->plan.rows)
                    if (row.incoming && !row.skip) {
                        m->select(key);
                        break;
                    }
            rebuild = true;
        }
        if (done(m->writing)) {
            m->writing.get();
            m->notice = tr(m->checking ? "plugins.verified" : "plugins.backup_saved");
            m->checking = false;
            rebuild = true;
        }
    } catch (const std::exception& ex) {
        m->notice = ex.what();
        m->checking = false;
        rebuild = true;
    }
}
void App::sdk_plugin_directory(const fs::path& folder) {
    if (!extension_manager || extension_manager->busy() || extension_manager->pending())
        return;
    try {
        auto state = plugin_profile(*this);
        Plugins inspected({});
        inspected.scan(folder);
        const auto path = inspected.directory();
        if (path == plugins.directory()) {
            plugins.scan(folder);
            auto skipped = sdk::restore_enabled(plugins, state, opts.discovered_plugins);
            plugin_scan_error = skipped.empty() ? std::string{} : tr("plugins.review_needed") + skipped;
            extension_manager = std::make_shared<ExtensionManager>(*this);
        } else {
            auto m = std::make_shared<ExtensionManager>(*this);
            m->plan = sdk::Plan(inspected, state, path);
            m->plan.relocating = m->path_changed = true;
            m->notice = tr("plugins.path_pending");
            extension_manager = std::move(m);
        }
    } catch (const std::exception& ex) {
        extension_manager->notice = tr("sdk.scan_error") + ex.what();
    }
    rebuild = true;
}
void App::choose_plugins() {
    if (dialog || !extension_manager || extension_manager->busy() || extension_manager->pending())
        return;
    dialog = true;
    window->open_folder([this, owner = extension_manager](std::string path) {
        dialog = false;
        if (!path.empty() && owner == extension_manager)
            sdk_plugin_directory(path_of(path));
    });
}
void App::ExtensionManager::stage(const std::vector<ui::PickedPhoto>& files) {
    if (busy())
        return;
    notice = tr("plugins.reading");
    reading = std::async(std::launch::async, [selection = plan, files]() mutable {
        std::vector<fs::path> paths;
        for (auto& file : files)
            paths.push_back(path_of(file.path));
        selection.import_files(paths);
        return std::move(selection);
    });
}
void App::sdk_manager_import(std::vector<ui::PickedPhoto> files) {
    auto manager = extension_manager;
    if (!manager || manager->busy() || dialog || trust_request || !manager->listing() || files.empty())
        return;
    manager->stage(files);
    rebuild = true;
}
void App::sdk_manager_drop(ui::DroppedFile file) {
    auto m = extension_manager;
    if (!m || m->busy() || trust_request || !m->listing() || !file.count || file.count > 256)
        return;
    if (file.index == 0)
        m->drops.clear();
    if (file.index != m->drops.size()) {
        m->drops.clear();
        m->notice = tr("plugins.incomplete_drop");
        rebuild = true;
        return;
    }
    m->drops.push_back({std::move(file.path), std::move(file.temporary)});
    if (m->drops.size() == file.count)
        sdk_manager_import(std::exchange(m->drops, {}));
}
void App::sdk_manager_restore(const std::map<std::string, bool>& states) {
    auto m = std::make_shared<ExtensionManager>(*this);
    for (auto& [key, row] : m->plan.rows)
        if (auto i = states.find(key); i != states.end() && i->second != row.enabled) {
            row.enabled = i->second;
            row.mode = PluginMode::SeparateProcess;
        }
    if (!m->pending())
        return;
    modal_plugins = rebuild = true;
    m->notice = tr("plugins.preview");
    extension_manager = std::move(m);
}
void App::sdk_manager_backup(bool configuration_only, bool all) {
    auto m = extension_manager;
    if (!m || m->busy() || dialog)
        return;
    std::vector<PluginInfo> items;
    for (auto& [id, item] : m->plan.rows)
        if (item.local && (all || id == m->selected))
            items.push_back(*item.local);
    if (items.empty())
        return;
    auto name = (all ? std::string("STAR-plugins") : items.front().id) +
                (configuration_only ? ".settings.json" : ".backup.zip");
    dialog = true;
    window->save_file(name, [this, m, items = std::move(items), configuration_only](std::string path) {
        dialog = false;
        if (path.empty() || m != extension_manager)
            return;
        m->notice = tr("plugins.writing");
        m->writing = std::async(std::launch::async, [items, prefs = preferences_.plugin_preferences,
                                                     tags = m->plan.previous.tags, path, configuration_only] {
            sdk::backup_plugins(items, prefs, path_of(path), configuration_only, tags);
        });
        rebuild = true;
    });
}
void App::sdk_manager_apply() {
    auto m = extension_manager;
    if (!m || m->busy() || dialog || trust_request || !m->pending())
        return;
    rebuild = true;
    try {
        auto evaluation = m->plan.evaluate();
        if (!evaluation.issues.empty()) {
            auto& [key, message] = *evaluation.issues.begin();
            m->select(key);
            m->notice = message;
            m->review = false;
            return;
        }
        for (const auto& item : evaluation.order)
            if (!m->plan.approved(item)) {
                trust_request = item;
                return;
            }
        if (settings_error)
            throw std::runtime_error(tr("settings.read_only"));
        m->plan.apply(plugins, preferences_.plugin_preferences, opts.settings);
        // A restored plugin setting is durable. Keep protected environment
        // groups in sync so that a later unrelated save cannot roll it back.
        for (auto& [id, row] : m->plan.rows)
            if (row.restore_settings && row.incoming && !row.skip && !row.use_local && !row.removed) {
                auto copy = [&](Preferences& prefs) {
                    auto& target = prefs.plugin_preferences;
                    auto& source = preferences_.plugin_preferences;
                    if (auto found = source.find(id); found != source.end())
                        target[id] = found->second;
                    else
                        target.erase(id);
                };
                if (auto old = preferences_.held.find(SettingsArea::Environment); old != preferences_.held.end()) {
                    auto next = std::make_shared<Preferences>(*old->second);
                    copy(*next);
                    old->second = std::move(next);
                }
                if (temporary_environment)
                    copy(temporary_environment->before);
            }
        if (opts.settings.empty())
            session_plugin_tags = std::move(m->plan.previous.tags);
        opts.plugins = plugins.directory();
        opts.discovered_plugins = m->plan.relative;
        plugin_scan_error.clear();
        auto next = std::make_shared<ExtensionManager>(*this);
        next->selected = m->selected;
        next->filter = m->filter;
        next->first_visible = m->first_visible;
        next->first_offset = m->first_offset;
        next->scroll = m->scroll;
        next->horizontal = m->horizontal;
        next->column_widths = m->column_widths;
        next->visible = m->visible;
        next->notice = tr(opts.settings.empty() ? "plugins.session" : "plugins.applied");
        extension_manager = std::move(next);
    } catch (const std::exception& ex) {
        m->notice = ex.what();
        m->review = false;
        m->plan.approvals.clear();
    }
}
}  // namespace retas::studio
#endif
