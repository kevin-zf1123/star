#include "config_comparison.hpp"
#include <algorithm>

namespace retas::studio {
void App::open_configuration(config::Origin origin) {
    if (configuration || dialog || settings_prompt || gesture || dragging || opening.valid())
        return;
    if (origin == config::Origin::Session && temporary_settings.empty())
        return;
    if (origin == config::Origin::Preferences &&
        (!valid_sheet_color() || !apply_autosave_interval() || !apply_performance()))
        return;
#ifndef RETAS_MOBILE
    if (origin == config::Origin::Preferences) {
        auto candidate = preferences_.plugin_preferences;
        if (!sdk_collect_preferences(candidate))
            return;
    }
#endif
    auto next = std::make_shared<config::Manager>();
    next->origin = origin;
    next->folder = preferences_.backup_folder;
    if (next->folder.empty() && !opts.settings.empty())
        next->folder = fs::absolute(opts.settings).parent_path() / "Backups";
    if (origin == config::Origin::Preferences)
        next->kind = config::Kind::Environment;
    if (origin == config::Origin::Input)
        next->kind = show_modifiers || key_editor->target == 2 ? config::Kind::Modifiers
                     : key_editor->target == 3                 ? config::Kind::Tools
                                                               : config::Kind::Shortcuts;
    try {
        if (next->session())
            next->preview(*this);
        else
            next->refresh();
    } catch (const std::exception& ex) {
        next->notice = tr(ex.what());
    }
    configuration = std::move(next);
    rebuild = true;
}

void App::apply_live_preferences(Preferences next) {
    if (next.cache_policy != preferences_.cache_policy) {
        const auto old = preferences_.cache_policy;
        preferences_.cache_policy = next.cache_policy;
        try {
            configure_cache();
        } catch (...) {
            preferences_.cache_policy = old;
            throw;
        }
    }
    if (next.language != preferences_.language)
        switch_language(next.language);
    if (next.canvas_antialias != preferences_.canvas_antialias)
        set_canvas_antialias(next.canvas_antialias);
    if (next.keep_all_previews != preferences_.keep_all_previews)
        keep_previews(next.keep_all_previews);
    if (next.exposure_cache != preferences_.exposure_cache)
        set_exposure_mode(next.exposure_cache);
    if (next.gpu_exposures != preferences_.gpu_exposures && !motion)
        clear_exposures();
    if (next.auto_shadow != preferences_.auto_shadow) {
        // The caller owns publication. This path also serves an unsaved editor draft.
        const auto was_open = modal_settings;
        modal_settings = true;
        toggle_shadow_sync();
        modal_settings = was_open;
    }
    if (next.vertical != vertical) {
        if (environment_edit && !environment_edit->layout)
            environment_edit->layout = panels.layout;
        change_timeline(next.vertical);
    }
    if (next.vsync != window->vsync())
        window->set_vsync(next.vsync);
    scene().set_theme(next.light ? ui::Theme::Light : ui::Theme::Dark);
    scene().set_glass(next.glass);
    if (next.table.through_on_flip != preferences_.table.through_on_flip)
        project.light_display().show_all = next.table.through_on_flip;
    auto durable_table = [](const Preferences& p) -> const LightOptions& {
        auto it = p.held.find(SettingsArea::Light);
        return it == p.held.end() ? p.table : it->second->table;
    };
    const auto& old_table = durable_table(preferences_);
    const auto& table = durable_table(next);
    const bool adjust = table.automatic && (!old_table.automatic || table.initial != old_table.initial ||
                                            table.decrease != old_table.decrease);
    if (table.original_opacity() != old_table.original_opacity()) {
        project.set_original_opacity(table.original_opacity());
        for (auto& [_, p] : parked)
            p.project.set_original_opacity(table.original_opacity());
    }
    if (next.onion_steps != preferences_.onion_steps)
        onion_steps = next.onion_steps;
    if (next.write_back != preferences_.write_back || next.autosave_seconds != preferences_.autosave_seconds ||
        next.every_step != preferences_.every_step) {
        autosave.check_edit = true;
        autosave.observed.reset();
        autosave.due = Clock::now() + std::chrono::seconds(next.every_step ? 60 : next.autosave_seconds);
    }
    if (next.liquid.touch != preferences_.liquid.touch)
        touch_policy(next.liquid.touch);
    options.physical_width = next.physical_width;
    options.live_antialias = next.live_antialias && next.canvas_antialias;
    if (next.timeline_edits != preferences_.timeline_edits)
        set_timeline_edit(next.timeline_edits);
    if (next.timeline_solo != preferences_.timeline_solo)
        solo_track = next.timeline_solo;
#ifndef RETAS_MOBILE
    if (environment_edit && preferences_.plugin_preferences != next.plugin_preferences)
        sdk_preferences.reset();
#endif
    preferences_ = std::move(next);
    if (!environment_edit)
        plugins.configure(preferences_.plugin_preferences);
    apply_paper_alignment();
    if (adjust && !preferences_.held.contains(SettingsArea::Light)) {
        adjust_reference_opacity(ReferenceScope::Drawing);
        adjust_reference_opacity(ReferenceScope::Shared);
    }
    composition.clear();
    scene().invalidate();
    cursor_dirty = rebuild = true;
}

namespace config {
namespace {
using Area = SettingsArea;
void resolve_keys(InputProfile& keys, const Resolution& resolution, std::size_t solution) {
    if (resolution.cycle && solution == resolution.owners.size() + 1)
        return;
    const auto& winner = resolution.owners.at(solution - 1);
    const auto& chord = resolution.chord;
    for (bool tool : {false, true})
        for (auto& b : tool ? keys.tools : keys.menu) {
            if (b.scope == chord.scope && b.key == chord.key && b.modifiers == chord.mods &&
                !(tool == winner.tool && winner.matches(b)))
                b.key = b.modifiers = 0;
        }
}
void apply_tool_edits(Values& values) {
    if (values.tool_edits.empty())
        return;
    auto& profile = values.keys;
    auto document = exchange::parse(profile.encoded(values.tools));
    for (const auto& [slot, fields] : values.tool_edits) {
        auto* object = &document;
        if (!slot.empty()) {
            auto& all = document.at("subtools");
            auto row = std::ranges::find_if(all, [&](const auto& item) { return item.at("id") == slot; });
            if (row == all.end())
                throw std::invalid_argument("backup.dependency");
            object = &*row;
        }
        for (auto& [name, v] : fields) {
            const auto path = Json::json_pointer(name);
            if (v.is_null()) {
                const auto parent = path.parent_pointer();
                if (std::as_const(*object).contains(path))
                    object->at(parent).erase(path.back());
            } else
                (*object)[path] = v;
        }
    }
    auto next = InputProfile::decode(document.dump(), values.tools);
    for (const auto& s : profile.subtools)
        if (s.owns_tip() && s.options.ink_style && next.slot(s.id))
            next.add_brush(s.as_preset(), values.tools);
    profile = std::move(next);
}
}  // namespace
void validate_keys(Values& values) {
    // encoded() snapshots the selected tool's live controls. After selecting
    // a different slot, project its own settings before making that snapshot.
    for (const auto& [_, id] : values.keys.selected)
        values.keys.project(id, values.tools);
    apply_tool_edits(values);
    auto& p = values.keys;
    // Keeping a shortcut or modifier while removing its destination would
    // turn a selective restore into an implicit change to another row.
    for (const auto& b : p.tools)
        if (b.key && values.removed_slots.contains(b.subtool))
            throw std::invalid_argument("backup.dependency");
    for (const auto& r : p.rules)
        if (values.removed_slots.contains(r.target) || values.removed_slots.contains(r.subtool))
            throw std::invalid_argument("backup.dependency");
    // Remove routes before the tips they used. A reference that is still
    // active after projection must prevent the entire change from publishing.
    for (bool tips : {false, true})
        for (const auto& id : values.removed_slots)
            if (auto* slot = p.slot(id); slot && slot->owns_tip() == tips && !p.remove_subtool(id))
                throw std::invalid_argument("backup.dependency");
    values.removed_slots.clear();
    for (const auto& b : p.menu)
        if (b.name.starts_with("AUTO_") && std::ranges::find(p.actions, b.name, &AutoAction::id) == p.actions.end())
            throw std::invalid_argument("backup.dependency");
    for (auto& action : p.actions)
        for (const auto& step : action.steps) {
            if (step.starts_with("BRUSH/") && !p.slot(step.substr(6)))
                throw std::invalid_argument("backup.dependency");
            if (step.starts_with("TOOL/") && !native_tool(step.substr(5)))
                throw std::invalid_argument("backup.dependency");
        }
    for (auto& slot : p.subtools) {
        if (!slot.material.empty()) {
            auto* source = p.slot(slot.material);
            if (!source || !source->owns_tip() || !source->options.ink_style)
                throw std::invalid_argument("backup.dependency");
            slot.bind_material(*source);
        }
        p.selected.try_emplace(slot.tool, slot.id);
    }
    for (const auto& [id, parent] : p.box_parent) {
        if (!toolbox_owner(id) || (parent.starts_with("#class/") && !p.custom_classes.contains(parent)))
            throw std::invalid_argument("backup.dependency");
    }
    std::erase_if(p.tools, [&](const auto& b) {
        return !b.key && b.name.starts_with("#class/") && !p.custom_classes.contains(b.name);
    });
    p.populate_tool_bindings();
    for (const auto& b : p.tools)
        if ((!b.subtool.empty() && !p.slot(b.subtool)) ||
            (b.name.starts_with("#class/") && !p.custom_classes.contains(b.name)))
            throw std::invalid_argument("backup.dependency");
    for (const auto& r : p.rules)
        if ((!r.subtool.empty() && !p.slot(r.subtool)) || (!r.target.empty() && !p.slot(r.target)))
            throw std::invalid_argument("backup.dependency");
    for (auto& [_, id] : p.selected)
        p.project(id, values.tools);
    auto check = values.tools;
    (void)InputProfile::decode(p.encoded(values.tools), check);
}
namespace {
void apply_extensions(App& app, const Values& values) {
#ifndef RETAS_MOBILE
    // An imported preference file is a suggestion, never an authorization.
    app.sdk_manager_restore(values.extensions);
#else
    (void)app;
    (void)values;
#endif
}
}  // namespace

Values capture_values(App& app, Origin origin) {
    auto p = app.preferences_;
#ifndef RETAS_MOBILE
    if (origin == Origin::Preferences && !app.sdk_collect_preferences(p.plugin_preferences))
        throw std::invalid_argument("sdk.invalid_value");
#endif
    if (!app.appearance.system_theme)
        p.light = app.scene().theme() == ui::Theme::Light;
    p.vertical = app.vertical;
    p.vsync = app.window->vsync();
    p.glass = app.scene().glass();
    p.appearance = app.appearance;
    const auto* editor = origin == Origin::Input && app.key_editor ? &*app.key_editor : nullptr;
    if (editor && editor->restored_groups) {
        p.liquid.groups() = editor->restored_groups->liquid.groups();
        p.restore(Area::ToolOptions, *editor->restored_groups);
    }
    Values result;
    result.preferences = encode_preferences(p);
    result.wallpaper = app.wallpaper.image;
    result.image_name = app.appearance.name;
    result.keys = editor ? editor->profile : app.keys;
    result.tools = editor ? editor->tool_options : app.options;
    result.keys.store_tools(result.tools);
    if (origin != Origin::Preferences)
        capture_brushes(result);
    if (origin == Origin::Session) {
        if (app.temporary_color)
            result.colors.emplace(app.project_serial, app.profile);
        for (const auto& [serial, p] : app.parked)
            if (p.temporary_color)
                result.colors.emplace(serial, p.profile);
        if (app.temporary_playback)
            result.playback[app.project_serial] = app.playback_settings();
        for (const auto& [serial, p] : app.parked)
            if (p.temporary_playback)
                result.playback[serial] = {p.range_begin,           p.range_end,
                                           p.loop_motion,           p.temporary_playback->visible,
                                           p.motion_selection.mode, p.motion_selection.custom};
        if (app.temporary_timing && app.panels.layout.panels.contains(app.temporary_timing->view))
            result.timeline = app.timing_values(app.temporary_timing->view);
        if (app.temporary_plate && app.temporary_plate->first == app.project_serial)
            result.plate = app.liquid.pages.background;
    }
    for (auto& info : app.plugins.entries())
        result.extensions.emplace(info.id, info.active);
    return result;
}
Values persistent_values(App& app, const Values& current) {
    auto result = current;
    if (!app.preferences_.held.empty()) {
        auto prefs = decode_preferences(current.preferences);
        for (auto& [area, saved] : app.preferences_.held)
            prefs.restore(area, *saved);
        result.preferences = encode_preferences(prefs);
        if (app.temporary_environment) {
            result.wallpaper = app.temporary_environment->wallpaper.image;
            result.image_name = app.temporary_environment->appearance.name;
        }
    }
    result.keys = app.persistent_input(current.keys);
    if (!app.temporary_brushes.empty() || app.temporary_input) {
        for (const auto& [id, preset] : app.temporary_brushes)
            if (result.keys.slot(id))
                result.keys.add_brush(preset, result.tools);
        capture_brushes(result);
    }
    for (auto& [serial, profile] : result.colors)
        if (auto* state = app.session(serial))
            profile = state->stored_profile();
    for (auto& [serial, play] : result.playback)
        if (auto* state = app.session(serial))
            play = *state->temporary_playback;
    if (result.timeline)
        result.timeline = app.temporary_timing;
    if (current.plate && app.temporary_plate)
        result.plate = app.temporary_plate->second;
    if (app.temporary_input)
        for (auto& [_, id] : result.keys.selected)
            result.keys.project(id, result.tools);
    return result;
}
void Manager::preview(App& app) {
    auto next = std::make_shared<Comparison>();
    next->right = capture_values(app, origin);
    next->saved = persistent_values(app, next->right);
    next->left = session() ? next->saved : next->right;
    Kind content = Kind::All;
    std::string label;
    if (!session()) {
        if (!selected)
            throw std::invalid_argument("backup.pick");
        auto& entry = versions.at(*selected);
        if (!entry.error.empty())
            throw std::invalid_argument("backup.invalid");
        read_version(next->left, entry, entry.path);
        content = entry.kind;
        label = entry.title;
        if (origin == Origin::Preferences && content != Kind::Environment) {
            if (content != Kind::All)
                throw std::invalid_argument("backup.other_area");
            content = Kind::Environment;
        }
        if (origin == Origin::Input && (content == Kind::Environment || content == Kind::Extensions))
            throw std::invalid_argument("backup.other_area");
    } else
        label = tr("settings.session");
    next->build(*this, app, content);
    comparison = std::move(next);
    caption = std::move(label);
    deleting = false;
}
void Manager::back() {
    comparison.reset();
    rows.clear();
    conflicts.clear();
    picked = conflict = 0;
    detail.reset();
    last_click = {};
    scroll = 0;
    notice.clear();
    if (selected && *selected < versions.size())
        kind = versions[*selected].kind;
}

void Comparison::commit(Manager& m, App& app) {
    if (!m.ready())
        throw std::invalid_argument("backup.resolve_first");
    auto live = right, disk = saved;
    project(m, live, disk);
    for (std::size_t i = 0; i < problems.size(); ++i) {
        if (problems[i].live)
            resolve_keys(live.keys, problems[i], m.conflicts.at(i).solution);
        if (problems[i].saved)
            resolve_keys(disk.keys, problems[i], m.conflicts.at(i).solution);
    }
    bool input_changed = false, prefs_changed = false, plugins_changed = false;
    bool brushes_changed = false, colors_changed = false, groups_changed = false;
    for (const auto& row : m.rows) {
        if (row.selected == Side::Unset || (!m.session() && row.selected == Side::Right))
            continue;
        groups_changed |= row.kind == Kind::Tools;
        if (row.area == Area::Input)
            input_changed = true;
        else if (row.area == Area::Extensions)
            plugins_changed = true;
        else if (row.area == Area::Brush)
            brushes_changed = true;
        else if (row.area == Area::Color)
            colors_changed = true;
        else
            prefs_changed = true;
    }
    input_changed |= brushes_changed;
    if (input_changed) {
        merge_brushes(live, right);
        validate_keys(live);
        if (groups_changed)
            check_materials(live.keys);
        if (m.origin != Origin::Input) {
            merge_brushes(disk, saved);
            validate_keys(disk);
            if (groups_changed)
                check_materials(disk.keys);
        }
    }
    if (m.origin == Origin::Input) {
        if (!app.key_editor)
            throw std::invalid_argument("backup.other_area");
        if (input_changed || groups_changed) {
            auto& editor = *app.key_editor;
            editor.profile = std::move(live.keys);
            editor.tool_options = std::move(live.tools);
            if (groups_changed)
                editor.restored_groups = std::make_shared<Preferences>(decode_preferences(live.preferences));
            std::erase_if(editor.new_brushes, [&](const auto& id) { return !editor.profile.slot(id); });
            for (std::size_t i = 0; i < changes.size(); ++i)
                if ((!changes[i].slot.empty() || changes[i].field) && m.rows[i].selected == Side::Left)
                    editor.edited_slots.insert(changes[i].slot);
            editor.chosen = editor.scroll = 0;
            editor.reset_capture();
            editor.dirty = true;
            editor.hint = tr("backup.loaded_draft");
        }
        return;
    }
    auto next = decode_preferences(live.preferences);
    next.held = app.preferences_.held;
    next.cache_policy.disk = app.preferences_.cache_policy.disk;
    next.backup_folder = app.preferences_.backup_folder;
    next.csp_tools = app.preferences_.csp_tools;
    next.csp_materials = app.preferences_.csp_materials;
    auto next_image =
        live.wallpaper == right.wallpaper ? app.wallpaper : App::background_image(live.wallpaper, live.image_name);
    auto appearance = next.appearance;
    if (live.wallpaper != right.wallpaper)
        appearance.background.clear();
    appearance.name = live.image_name;
    if (m.origin == Origin::Preferences) {
        if (!app.environment_edit)
            throw std::invalid_argument("backup.other_area");
        if (prefs_changed) {
            // Only the preferences tab is a draft here. Leave child dialogs'
            // independently committed values outside this transaction.
            auto preview = app.preferences_;
            preview.restore(Area::Environment, next);
            next = std::move(preview);
            next.appearance = app.preferences_.appearance;
            app.apply_live_preferences(std::move(next));
#ifndef RETAS_MOBILE
            // "live" already contains the unselected drafts. A selected backup
            // can match the opening values while replacing an edited page.
            app.sdk_preferences.reset();
#endif
            app.appearance = std::move(appearance);
            app.wallpaper = std::move(next_image);
            app.paper_edit.reset();
            app.performance_editing = false;
        }
        return;
    }

    auto persistent = decode_preferences(disk.preferences);
    persistent.backup_folder = app.preferences_.backup_folder;
    persistent.csp_tools = app.preferences_.csp_tools;
    persistent.csp_materials = app.preferences_.csp_materials;
    auto pending = app.temporary_settings;
    Comparison remainder;
    if (!pending.empty()) {
        remainder.left = disk;
        remainder.right = live;
        if (prefs_changed)
            remainder.preferences(app, input_changed);
        if (input_changed)
            remainder.input(Kind::All);
        if (input_changed)
            remainder.brush_options();
        if (colors_changed || prefs_changed)
            remainder.project_options(app);
        std::erase_if(pending, [&](Area area) {
            if (area == Area::Input   ? !input_changed
                : area == Area::Brush ? !input_changed
                : area == Area::Color ? !colors_changed
                                      : !prefs_changed)
                return false;
            return std::ranges::none_of(remainder.rows,
                                        [&](const Row& row) { return row.area == area && row.different; });
        });
    }
    const bool save_prefs = prefs_changed && (disk.preferences != saved.preferences ||
                                              disk.wallpaper != saved.wallpaper || disk.image_name != saved.image_name);
    const bool replace_image = disk.wallpaper != saved.wallpaper || disk.image_name != saved.image_name;
    const bool save_keys = input_changed && disk.keys.encoded(disk.tools) != saved.keys.encoded(saved.tools);
    if ((save_prefs || save_keys) && (app.opts.settings.empty() || app.settings_error))
        throw std::runtime_error("settings.read_only");
    if (next.cache_policy.directory != app.preferences_.cache_policy.directory &&
        !next.cache_policy.directory.empty() && !fs::is_directory(next.cache_policy.directory))
        throw std::invalid_argument("cache.directory_error");
    if (colors_changed)
        store_colors(app, live, disk, saved);
    if (save_keys)
        app.publish_input(disk.keys, disk.tools);
    bool wrote_prefs = false;
    try {
        if (save_prefs) {
            if (replace_image) {
                persistent.appearance.background.clear();
                persistent.appearance.name = disk.image_name;
                app.publish_preferences(persistent, App::background_image(disk.wallpaper, disk.image_name));
            } else
                persistent.save(app.opts.settings);
            wrote_prefs = true;
        }
        if (input_changed)
            store_brushes(app, disk.keys, saved.keys);
    } catch (...) {
        if (save_keys)
            app.publish_input(saved.keys, saved.tools);
        if (wrote_prefs) {
            auto rollback = decode_preferences(saved.preferences);
            rollback.backup_folder = app.preferences_.backup_folder;
            rollback.csp_tools = app.preferences_.csp_tools;
            rollback.csp_materials = app.preferences_.csp_materials;
            rollback.save(app.opts.settings);
            if (replace_image && persistent.appearance.background != rollback.appearance.background)
                app.discard_background(persistent.appearance.background);
        }
        throw;
    }
    // Keep the previous background until the library and profile have both
    // committed. A failed all-settings restore can still refer to that file.
    if (wrote_prefs && replace_image && persistent.appearance.background != app.preferences_.appearance.background)
        app.discard_background(app.preferences_.appearance.background);
    auto restore_environment =
        prefs_changed ? app.environment_checkpoint(SettingsChoice::Save) : std::function<void()>{};
    auto restore_input = input_changed ? app.input_checkpoint(EditKind::Bindings, true) : std::function<void()>{};
    if (prefs_changed) {
        auto retained = app.project.light_version().display;
        if (saved.preferences.at("lightTable").at("throughOnFlip") != persistent.table.through_on_flip)
            retained.show_all = persistent.table.through_on_flip;
        if (saved.preferences.at("onionSteps") != disk.preferences.at("onionSteps")) {
            retained.steps = persistent.onion_steps;
            retained.onion = app.onion;
        }
        next.held.clear();
        for (auto area : pending)
            if (area != Area::Input && area != Area::Brush && area != Area::Color)
                next.protect(area, persistent);
        if (live.wallpaper == disk.wallpaper) {
            appearance.background = persistent.appearance.background;
            next_image.png.clear();
        }
        next.appearance = persistent.appearance;
        app.apply_live_preferences(std::move(next));
        app.appearance = std::move(appearance);
        app.wallpaper = std::move(next_image);
        if (live.timeline) {
            app.restore_timing(*live.timeline);
            app.temporary_timing = live.timeline != disk.timeline ? disk.timeline : std::nullopt;
            if (disk.timeline->project == app.project_serial) {
                retained.earlier = disk.timeline->earlier;
                retained.later = disk.timeline->later;
                retained.color_onion = disk.timeline->tint;
            }
        }
        app.project.preview_light_display(retained);
        for (auto& [serial, play] : live.playback) {
            auto* state = app.session(serial);
            if (!state)
                continue;
            const auto& prior = disk.playback.at(serial);
            if (prior != saved.playback.at(serial))
                app.home.save_playback(state->project, prior);
            if (play == prior)
                state->temporary_playback.reset();
            else
                state->temporary_playback = prior;
            state->set_playback_settings(play);
            if (state == &app)
                if (auto id = app.playback_timeline()) {
                    app.panels.layout.panels.at(id).play_visible = play.visible;
                    app.panels.changed = true;
                }
        }
        if (live.plate && app.temporary_plate) {
            app.liquid.pages.background = *live.plate;
            if (live.plate == disk.plate)
                app.temporary_plate.reset();
        }
        if (!pending.contains(Area::Environment))
            app.temporary_environment.reset();
        else if (auto& before = app.temporary_environment) {
            before->before = persistent;
            before->appearance = persistent.appearance;
            before->wallpaper = {disk.wallpaper, {}, disk.image_name};
            before->vertical = persistent.vertical;
            before->theme = persistent.light ? ui::Theme::Light : ui::Theme::Dark;
            before->glass = persistent.glass;
            before->vsync = persistent.vsync;
        }
    }
    if (input_changed) {
        app.keys = std::move(live.keys);
        app.options = std::move(live.tools);
        app.options.physical_width = app.preferences_.physical_width;
        app.options.live_antialias = app.preferences_.canvas_antialias && app.preferences_.live_antialias;
        for (auto& [id, preset] : app.temporary_brushes)
            if (auto* item = disk.keys.slot(id))
                preset = item->as_preset();
        std::erase_if(app.temporary_brushes, [&](const auto& entry) {
            const auto& id = entry.first;
            for (std::size_t i = 0; i < remainder.rows.size(); ++i)
                if (remainder.rows[i].area == Area::Brush && remainder.rows[i].different &&
                    remainder.changes[i].slot == id)
                    return false;
            return true;
        });
        if (app.temporary_input) {
            auto& temp = *app.temporary_input;
            if (pending.contains(Area::Input)) {
                temp.before = std::move(disk.keys);
                std::erase_if(temp.brushes, [&](auto& id) { return temp.before.slot(id) || !app.keys.slot(id); });
                std::erase_if(temp.slots, [&](auto& id) {
                    for (std::size_t i = 0; i < remainder.changes.size(); ++i)
                        if (remainder.changes[i].slot == id && remainder.rows[i].different)
                            return false;
                    return true;
                });
            } else
                app.temporary_input.reset();
        }
        if (groups_changed)
            app.liquid.last_member.clear();
        app.cancel_helpers();
        app.resolve_tool();
    }
    app.temporary_settings = std::move(pending);
    if (plugins_changed)
        apply_extensions(app, live);
    app.configure_history();
    if (restore_environment)
        restore_environment();
    if (restore_input)
        restore_input();
    app.reset_history_observers();
}
void Manager::apply(App& app) {
    if (!comparison || !ready())
        return;
    comparison->commit(*this, app);
    app.rebuild = true;
    app.message(tr(app.modal_plugins                                          ? "plugins.preview"
                   : origin == Origin::Input || origin == Origin::Preferences ? "backup.loaded_draft"
                                                                              : "backup.applied"));
    if (session() && !app.temporary_settings.empty())
        preview(app);
    else
        app.configuration.reset();
}
}  // namespace config
}  // namespace retas::studio
