#include "app.hpp"
#include <algorithm>
#include <tuple>

namespace retas::studio {
namespace {
using Area = SettingsArea;
using Choice = SettingsChoice;
using ui::Id;
using ui::Kind;
using ui::Rect;
using ui::Widget;

}  // namespace
std::string config::area_title(Area area) {
    switch (area) {
    case Area::Environment:
        return tr("key_manager.settings");
    case Area::Input:
        return tr("settings.input");
    case Area::Compact:
        return tr("liquid.title");
    case Area::ToolOptions:
        return tr("backup.tool_groups");
    case Area::Pager:
        return tr("pager.settings");
    case Area::Light:
        return tr("light.title");
    case Area::Pressure:
        return tr("settings.tablet");
    case Area::Extensions:
        return tr("backup.extensions");
    case Area::Movie:
        return tr("movie.settings");
    case Area::Print:
        return tr("key_manager.print_setup");
    case Area::Finish:
        return tr("finish.profile");
    case Area::Motion:
        return tr("key_manager.playback_settings");
    case Area::Timeline:
        return tr("timeline.timeline_onion_skin");
    case Area::Color:
        return tr("icc.settings");
    case Area::Brush:
        return tr("brush.library");
    }
    return {};
}

namespace {
// Use the same fields for net change detection and rollback. Other panels
// can commit independently even when opened from the preferences window.
auto environment_fields(auto& p) {
    return std::tie(p.language, p.snap, p.placement, p.cursors, p.bridge_drag_gaps, p.trackpad_pan, p.trackpad_rotate,
                    p.trackpad_zoom, p.trackpad_swipe, p.suggest_mapping, p.reopen, p.write_back, p.autosave_seconds,
                    p.every_step, p.implicit_canvas, p.physical_width, p.exponential_size, p.brush_size_base, p.history,
                    p.plugin_preferences, p.live_antialias, p.auto_shadow, p.shadow_tool, p.canvas_antialias,
                    p.cache_policy, p.film_cache, p.gpu_exposures, p.exposure_cache, p.four_point, p.drag_align,
                    p.skip_align_preview, p.direct_half, p.inbetween.values, p.extra_onions, p.keep_all_previews,
                    p.saved_minimum_width, p.light, p.vertical, p.vsync, p.glass, p.appearance, p.paper_alignment,
                    p.hover);
}
auto compact_fields(auto& p) {
    auto& l = p.liquid;
    return std::tie(l.subtools, l.touch, l.taps, l.draft, l.draft_swipe, l.workspace_swipe, l.pencil, l.rotate,
                    l.quick_fit, l.clipboard, l.rapid, l.reduce_motion, l.group_order, l.child_order, l.tools,
                    l.presets);
}
auto tool_fields(auto& p) {
    return std::tie(p.line_selection, p.slide_fill, p.fill_over, p.bucket, p.normalize_sut_multiply);
}
}  // namespace

bool Preferences::same_environment(const Preferences& p) const {
    return environment_fields(*this) == environment_fields(p);
}
bool Preferences::same_compact(const Preferences& p) const {
    return compact_fields(*this) == compact_fields(p);
}
bool Preferences::same_tool_options(const Preferences& p) const {
    return tool_fields(*this) == tool_fields(p);
}
void Preferences::protect(Area area, const Preferences& before) {
    if (held.contains(area))
        return;
    auto original = std::make_shared<Preferences>(before);
    original->held.clear();
    held.emplace(area, std::move(original));
}
void Preferences::restore(Area area, const Preferences& p) {
    switch (area) {
    case Area::Environment:
        environment_fields(*this) = environment_fields(p);
        break;
    case Area::Compact:
        compact_fields(*this) = compact_fields(p);
        break;
    case Area::ToolOptions:
        tool_fields(*this) = tool_fields(p);
        break;
    case Area::Pager:
        liquid.suffixes = p.liquid.suffixes;
        liquid.page_return = p.liquid.page_return;
        liquid.show_background = p.liquid.show_background;
        break;
    case Area::Light:
        table = p.table;
        break;
    case Area::Pressure:
        pressure_curves = p.pressure_curves;
        tilt_curves = p.tilt_curves;
        eraser_buttons = p.eraser_buttons;
        break;
    case Area::Movie:
        video_export = p.video_export;
        break;
    case Area::Print:
        page = p.page;
        break;
    case Area::Finish:
        finish_export = p.finish_export;
        break;
    case Area::Motion:
        motion_playhead = p.motion_playhead;
        motion_shadow = p.motion_shadow;
        break;
    case Area::Timeline:
        timeline_thumbnails = p.timeline_thumbnails;
        timeline_edits = p.timeline_edits;
        timeline_solo = p.timeline_solo;
        all_tracks = p.all_tracks;
        background_opacity = p.background_opacity;
        onion_steps = p.onion_steps;
        break;
    default:
        break;
    }
}

void App::settings_modal(Widget modal, Id close, std::function<void()> exit, Rect control) {
    const auto parent = modal.id;
    if (control.empty())
        control = {modal.bounds.w - 44, 7, 32, 32};
    modal.on_event = [exit](auto& s, Id id, const ui::Event& e) {
        if (e.type == ui::Input::Dismiss || (e.type == ui::Input::Down && !s.bounds(id).contains(e.position)))
            exit();
    };
    put(std::move(modal));
    icon(close, parent, control, Glyph::Close, tr("settings.close"), std::move(exit));
}

void App::dismiss_settings() {
    const auto id = scene().modal();
    if (id && !dialog) {
        const auto callback = scene().get(id).on_event;
        if (callback)
            callback(scene(), id, ui::Event{ui::Input::Dismiss});
    }
}

void App::request_settings_exit(Area area, bool changed, std::function<void(Choice)> finish, bool save) {
    if (dialog || settings_prompt)
        return;
    if (!changed) {
        finish(Choice::Discard);
        return;
    }
    settings_notice.clear();
    settings_prompt = ExitPrompt{area, std::move(finish), save};
    rebuild = true;
}

void App::apply_preferences(Area area, Preferences next, Choice choice) {
    const auto before = preferences_;
    if (choice == Choice::Session) {
        next.protect(area, preferences_);
        temporary_settings.insert(area);
        message(tr("settings.session_hint"));
    } else if (choice == Choice::Save) {
        next.held.erase(area);
        next.save(opts.settings);
        temporary_settings.erase(area);
    } else {
        return;
    }
    preferences_ = std::move(next);
    remember_preferences(before, area, choice);
}

void App::begin_environment() {
    if (environment_edit)
        return;
    environment_edit.emplace(EnvironmentEdit{preferences_, appearance, wallpaper, background_error, scene().theme(),
                                             scene().glass(), vertical, window->vsync()});
    preferences_.protect(Area::Environment, preferences_);
}
bool App::environment_changed() const {
    if (!environment_edit)
        return false;
    const auto& start = *environment_edit;
#ifndef RETAS_MOBILE
    if (sdk_preferences_dirty())
        return true;
#endif
    return !preferences_.same_environment(start.before) || appearance != start.appearance ||
           wallpaper.image != start.wallpaper.image ||
           (!appearance.system_theme && window->scene().theme() != start.theme) ||
           window->scene().glass() != start.glass || vertical != start.vertical || window->vsync() != start.vsync ||
           (interval_edit && *interval_edit != std::to_string(start.before.autosave_seconds)) ||
           (paper_edit && appearance.sheet == WorkspaceAppearance::Sheet::Custom && !valid_paper_color(*paper_edit)) ||
           performance_changed();
}
void App::restore_environment(const EnvironmentEdit& start) {
    const auto& old = start.before;
    const bool cache_changed = old.cache_policy != preferences_.cache_policy;
    const bool exposure_changed =
        old.exposure_cache != preferences_.exposure_cache || old.gpu_exposures != preferences_.gpu_exposures;
    if (old.language != preferences_.language)
        switch_language(old.language);
    if (old.keep_all_previews != preferences_.keep_all_previews)
        keep_previews(old.keep_all_previews);
    if (old.auto_shadow != preferences_.auto_shadow)
        toggle_shadow_sync();
    set_canvas_antialias(old.canvas_antialias);
    preferences_.restore(Area::Environment, old);
    if (auto it = old.held.find(Area::Environment); it != old.held.end())
        preferences_.held[Area::Environment] = it->second;
    else
        preferences_.held.erase(Area::Environment);
    options.physical_width = old.physical_width;
    options.live_antialias = old.live_antialias && old.canvas_antialias;
    if (cache_changed)
        configure_cache();
    if (exposure_changed)
        clear_exposures();
    if (vertical != start.vertical) {
        if (start.layout && environment_edit) {
            panels.layout = *start.layout;
            vertical = start.vertical;
            panels.changed = true;
        } else
            change_timeline(start.vertical);
    }
    if (window->vsync() != start.vsync)
        window->set_vsync(start.vsync);
    scene().set_theme(start.theme);
    scene().set_glass(start.glass);
    appearance = start.appearance;
    wallpaper = start.wallpaper;
    background_error = start.background_error;
    autosave.observed.reset();
    autosave.check_edit = true;
    autosave.due = Clock::now() + std::chrono::seconds(old.every_step ? 60 : old.autosave_seconds);
    cursor_dirty = true;
    scene().invalidate();
}
bool App::finish_environment(Choice choice) {
    if (background_job.valid() || !environment_edit)
        return false;
    auto candidate = preferences_.plugin_preferences;
#ifndef RETAS_MOBILE
    if (choice != Choice::Discard && !sdk_collect_preferences(candidate))
        return false;
#endif
    auto remember = environment_checkpoint(choice);
    if (choice == Choice::Discard) {
        if (environment_changed())
            restore_environment(*environment_edit);
        else if (!temporary_environment)
            preferences_.held.erase(Area::Environment);
    } else {
        auto reveal = [this](unsigned page) {
#ifndef RETAS_MOBILE
            sdk_settings_tab = false;
#endif
            settings_page = page;
            rebuild = true;
            return false;
        };
        if (!valid_sheet_color())
            return reveal(7);
        if (!apply_autosave_interval())
            return reveal(3);
        if (!apply_performance())
            return reveal(6);
        const bool changed = environment_changed();
        if (choice == Choice::Save || changed) {
            if (!appearance.system_theme)
                preferences_.light = scene().theme() == ui::Theme::Light;
            preferences_.vertical = vertical;
            preferences_.vsync = window->vsync();
            preferences_.glass = scene().glass();
        }
        if (choice == Choice::Save) {
            if (!input_error && !opts.settings.empty())
                write_input_settings(keys, options);
            // The settings file publishes the entire environment atomically.
            // Do not expose a rejected plugin draft to a later save or retry.
            preferences_.plugin_preferences.swap(candidate);
            try {
                save_display_preferences();
            } catch (...) {
                preferences_.plugin_preferences.swap(candidate);
                throw;
            }
            temporary_environment.reset();
            temporary_settings.erase(Area::Environment);
            message(tr("dialogs.preferences_saved"));
        } else if (changed) {
            preferences_.plugin_preferences = std::move(candidate);
            if (!temporary_environment)
                temporary_environment = std::move(environment_edit);
            temporary_settings.insert(Area::Environment);
            message(tr("settings.session_hint"));
        } else if (!temporary_environment)
            preferences_.held.erase(Area::Environment);
    }
    environment_edit.reset();
#ifndef RETAS_MOBILE
    sdk_close_preferences();
#endif
    if (choice != Choice::Discard) {
        plugins.configure(preferences_.plugin_preferences);
        apply_paper_alignment();
        configure_history();
        if (remember)
            remember();
        reset_history_observers();
    }
    interval_edit.reset();
    paper_edit.reset();
    glass_edit = {};
    performance_editing = show_pen_reports = modal_settings = false;
    rebuild = true;
    return true;
}
void App::exit_environment(std::function<void()> after) {
    if (backdrop_edit) {
        finish_backdrop(false);
        return;
    }
    if (background_job.valid()) {
        message(tr("display.loading"));
        return;
    }
    request_settings_exit(Area::Environment, environment_changed(), [this, after](Choice choice) {
        if (finish_environment(choice) && after)
            after();
    });
}

void App::settings_overlay(Rect screen) {
    const float w = std::min(482.f, screen.w - 24);
    auto center = [&](float h) { return Rect{(screen.w - w) / 2, (screen.h - h) / 2, w, h}; };
    const bool writable = !opts.settings.empty() && !settings_error;
    if (!settings_prompt)
        return;
    const auto area = settings_prompt->area;
    auto back = [this] {
        settings_prompt.reset();
        rebuild = true;
    };
    auto choose = [this](Choice choice) {
        auto prompt = std::move(*settings_prompt);
        settings_prompt.reset();
        rebuild = true;
        try {
            prompt.choose(choice);
        } catch (const std::exception& e) {
            settings_notice = tr(e.what());
            settings_prompt = std::move(prompt);
        }
    };
    const bool narrow = w < 370;
    const float h = narrow ? 232 : 156;
    Widget card{SettingsPrompt, 0, Kind::Modal, center(h), 96};
    card.radius = 16;
    settings_modal(std::move(card), SettingsPromptClose, back);
    label(dynamic_id++, SettingsPrompt, {18, 8, w - 66, 32}, tr("settings.changed"), 17);
    label(dynamic_id++, SettingsPrompt, {18, 43, w - 36, 25}, config::area_title(area), 14);
    const bool can_save = settings_prompt->allow_save && (writable || area == Area::Color);
    label(dynamic_id++, SettingsPrompt, {18, 68, w - 36, 26},
          settings_notice.empty() ? tr(can_save ? "settings.temporary_hint" : "settings.read_only") : settings_notice,
          12);
    auto option = [&](Id id, int i, Choice choice, const char* text) {
        const float step = (w - 28) / 3;
        const auto box = narrow ? Rect{16, 100 + i * 41.f, w - 32, 34} : Rect{16 + i * step, 104, step - 5, 35};
        button(
            id, SettingsPrompt, box, tr(text), [choose, choice] { choose(choice); }, choice == Choice::Save,
            choice != Choice::Save || can_save);
    };
    option(SettingsDiscard, 0, Choice::Discard, "settings.discard");
    option(SettingsOnce, 1, Choice::Session, "dialogs.this_session");
    option(SettingsSave, 2, Choice::Save, "settings.save_exit");
}
}  // namespace retas::studio
