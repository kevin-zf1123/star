#include "app.hpp"
#include "edit_history.hpp"
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <algorithm>
#include <utility>

namespace retas::studio {
namespace {
using Kind = EditKind;
using Area = SettingsArea;
using Choice = SettingsChoice;
using Layout = StudioLayout;

// Keep navigation and panel contents out of workspace history. Opening a
// different tab, scrolling a list or choosing a cel is not a layout edit.
bool same_dock(const Layout& a, const Layout& b) {
    if (a.rulers != b.rulers || a.tabs != b.tabs || a.main_tabs != b.main_tabs || a.bars != b.bars)
        return false;
    const auto& x = a.dock.state();
    const auto& y = b.dock.state();
    if (x.root != y.root || x.nodes.size() != y.nodes.size() || x.floats.size() != y.floats.size())
        return false;
    for (const auto& [id, node] : x.nodes) {
        const auto it = y.nodes.find(id);
        if (it == y.nodes.end())
            return false;
        const auto& next = it->second;
        if (node.first != next.first || node.second != next.second || node.axis != next.axis ||
            node.fraction != next.fraction || node.fold != next.fold || node.tabs != next.tabs)
            return false;
        for (auto tab : node.tabs) {
            if (!a.panels.contains(tab) || !b.panels.contains(tab))
                continue;
            const auto& left = a.panels.at(tab);
            const auto& right = b.panels.at(tab);
            if (left.vertical != right.vertical || left.compact != right.compact ||
                left.keep_in_focus != right.keep_in_focus || left.independent_document != right.independent_document ||
                left.include_subfolders != right.include_subfolders || left.all_projects != right.all_projects ||
                left.kind != right.kind)
                return false;
        }
    }
    return std::ranges::is_permutation(x.floats, y.floats);
}
bool same_orbs(const Layout& a, const Layout& b) {
    if (a.standard_pager != b.standard_pager || a.orbs.size() != b.orbs.size() ||
        a.compact_pager_size != b.compact_pager_size)
        return false;
    for (auto& [id, entry] : a.orbs) {
        auto it = b.orbs.find(id);
        if (it == b.orbs.end())
            return false;
        auto copy = it->second;
        copy.open = entry.open;
        if (entry != copy)
            return false;
    }
    return true;
}
void restore_layout(App& app, Layout& other, bool orbs) {
    auto& current = app.panels.layout;
    auto next = current;
    auto restore_views = [&](const Layout& from) {
        for (const auto& [id, panel] : from.panels) {
            if (from.orbs.contains(id) != orbs)
                continue;
            if (current.panels.contains(id) && current.orbs.contains(id) != orbs)
                throw std::runtime_error("history.unavailable");
            auto live = current.panels.find(id);
            auto data = live == current.panels.end() || live->second.kind != panel.kind ? panel : live->second;
            data.vertical = panel.vertical;
            data.compact = panel.compact;
            data.keep_in_focus = panel.keep_in_focus;
            data.independent_document = panel.independent_document;
            data.include_subfolders = panel.include_subfolders;
            data.all_projects = panel.all_projects;
            next.panels.insert_or_assign(id, std::move(data));
        }
    };
    std::erase_if(next.panels, [&](const auto& row) { return current.orbs.contains(row.first) == orbs; });
    restore_views(other);
    if (orbs) {
        next.orbs = other.orbs;
        next.standard_pager = other.standard_pager;
        next.compact_pager_size = other.compact_pager_size;
        for (auto& [id, v] : next.orbs)
            if (current.orbs.contains(id))
                v.open = current.orbs.at(id).open;
    } else {
        next.dock = other.dock;
        next.bars = other.bars;
        next.main_tabs = other.main_tabs;
        next.front_document = other.front_document;
        next.tabs = other.tabs;
        next.rulers = other.rulers;
    }
    other = std::move(current);
    app.choose_layout(std::move(next));
}
auto bindings(auto& p) {
    return std::tie(p.original, p.imported, p.command_alt, p.command_control, p.flags, p.paging_enabled,
                    p.ordinary_digits, p.clone_mask, p.float_mask, p.select_mask, p.rotate_mask, p.zoom_out_mask,
                    p.shift_ink_mask, p.track_scroll_mask, p.range_mask, p.transform_frame_mask,
                    p.transform_points_mask, p.transform_ring_mask, p.menu, p.tools, p.rules, p.actions);
}
struct InputSnapshot {
    InputProfile keys;
    StrokeOptions options;
    brush::Library brushes;
    std::optional<App::TemporaryInput> temporary;
    decltype(App::temporary_brushes) temporary_brushes;
    explicit InputSnapshot(const App& app)
        : keys(app.keys), options(app.options), brushes(app.brush_book.edited), temporary(app.temporary_input),
          temporary_brushes(app.temporary_brushes) {
        keys.store_tools(options);
    }
    bool different(const InputSnapshot& other) const {
        if (keys.subtools.size() != other.keys.subtools.size() || brushes.size() != other.brushes.size())
            return true;
        for (std::size_t i = 0; i < keys.subtools.size(); ++i) {
            const auto& a = keys.subtools[i];
            const auto& b = other.keys.subtools[i];
            if (a.id != b.id || a.title != b.title || a.options.ink_style != b.options.ink_style ||
                a.quick != b.quick || a.shelf_group != b.shelf_group || a.toolbox != b.toolbox)
                return true;
        }
        // Selection alone can switch the projected values in StrokeOptions.
        // Compare the persistent properties after aligning the active slots.
        auto copy = keys;
        bindings(copy) = bindings(other.keys);
        copy.selected = other.keys.selected;
        copy.cycle_choices = other.keys.cycle_choices;
        auto current = options;
        for (const auto& [tool, id] : copy.selected)
            if (copy.slot(id))
                copy.project(id, current);
        return copy.encoded(current) != other.keys.encoded(other.options);
    }
    void exchange(App& app, bool keyboard, bool groups, bool persist) {
        InputSnapshot live(app);
        auto next = keyboard && !groups ? live.keys : keys;
        auto next_values = keyboard && !groups ? live.options : options;
        if (keyboard)
            bindings(next) = bindings(keys);
        else
            bindings(next) = bindings(live.keys);
        next.cycle_choices = live.keys.cycle_choices;
        for (const auto& [tool, id] : live.keys.selected)
            if (next.slot(id))
                next.selected[tool] = id;
        next_values.tool = live.options.tool;
        next_values.physical_width = live.options.physical_width;
        next_values.live_antialias = live.options.live_antialias;
        next_values.color = live.options.color;
        next_values.secondary_color = live.options.secondary_color;
        for (const auto& [tool, id] : next.selected)
            if (next.slot(id))
                next.project(id, next_values);
        if (next.slot(next.current(next_values.tool)))
            next.project(next.current(next_values.tool), next_values);
        if (persist && !app.opts.settings.empty() && !app.settings_error && !app.input_error)
            app.write_input_settings(next, next_values, keyboard);
        app.keys = std::move(next);
        app.options = std::move(next_values);
        if (keyboard) {
            app.temporary_input = temporary;
            if (temporary)
                app.temporary_settings.insert(SettingsArea::Input);
            else
                app.temporary_settings.erase(SettingsArea::Input);
        }
        if (!keyboard || groups) {
            app.brush_book.edited = brushes;
            app.temporary_brushes = temporary_brushes;
            if (persist && app.brush_book.ready && !app.brush_book.protected_file && !app.brush_book.path.empty())
                app.brush_book.dirty = true;
        }
        app.size_steps = {};
        app.strokes.discard_prepared();
        app.resolve_tool();
        app.cursor_dirty = app.rebuild = true;
        *this = std::move(live);
    }
};
struct EnvironmentState {
    App::EnvironmentEdit live;
    std::optional<App::EnvironmentEdit> temporary;

    static App::EnvironmentEdit current(App& app) {
        return {app.preferences_,    app.appearance,      app.wallpaper, app.background_error,
                app.scene().theme(), app.scene().glass(), app.vertical,  app.window->vsync()};
    }
    explicit EnvironmentState(App& app)
        : live(app.environment_edit ? *app.environment_edit : current(app)), temporary(app.temporary_environment) {}
    bool changed(App& app) {
        // The history policy owns its stacks and cannot resurrect a cleared one.
        live.before.history = app.preferences_.history;
        return !live.before.same_environment(app.preferences_) || live.appearance != app.appearance ||
               live.wallpaper.image != app.wallpaper.image || live.theme != app.scene().theme() ||
               live.glass != app.scene().glass() || live.vertical != app.vertical ||
               live.vsync != app.window->vsync() || temporary.has_value() != app.temporary_environment.has_value();
    }
    void exchange(App& app, bool save) {
        if (app.environment_edit || app.background_job.valid())
            throw std::runtime_error("history.unavailable");
        EnvironmentState now(app);
        auto next = app.preferences_;
        next.restore(Area::Environment, live.before);
        next.history = app.preferences_.history;
        next.light = live.theme == ui::Theme::Light;
        next.vertical = live.vertical;
        next.vsync = live.vsync;
        next.glass = live.glass;
        if (auto prior = live.before.held.find(Area::Environment); prior != live.before.held.end())
            next.held[Area::Environment] = prior->second;
        else
            next.held.erase(Area::Environment);
        std::string retired;
        if (save && !app.opts.settings.empty() && !app.settings_error) {
            auto disk = next;
            if (temporary)
                disk.restore(Area::Environment, temporary->before);
            disk.held.erase(Area::Environment);
            disk.history = next.history;
            const auto& picture = temporary ? temporary->wallpaper : live.wallpaper;
            const auto& asset = disk.appearance.background;
            const auto root = app.opts.settings.parent_path();
            // Re-materialize an image removed when a later preference save
            // replaced it. History holds the immutable pixels, never a stale path.
            if (!asset.empty() && picture.image && !fs::is_regular_file(fs::symlink_status(root / path_of(asset))))
                app.publish_preferences(disk, App::background_image(picture.image, picture.name));
            else
                disk.save(app.opts.settings);
            if (app.preferences_.appearance.background != disk.appearance.background)
                retired = app.preferences_.appearance.background;
            next.appearance = disk.appearance;
            if (temporary) {
                temporary->before.appearance = temporary->appearance = disk.appearance;
                next.held.erase(Area::Environment);
                next.protect(Area::Environment, disk);
            } else {
                live.appearance = disk.appearance;
                live.wallpaper.png.clear();
            }
        }
        app.apply_live_preferences(std::move(next));
        app.appearance = std::move(live.appearance);
        app.wallpaper = std::move(live.wallpaper);
        app.background_error = std::move(live.background_error);
        app.temporary_environment = std::move(temporary);
        if (app.temporary_environment)
            app.temporary_settings.insert(Area::Environment);
        else
            app.temporary_settings.erase(Area::Environment);
        if (!retired.empty())
            app.discard_background(retired);
        *this = std::move(now);
    }
};

struct Visibility {
    struct Row {
        std::uint64_t layer{}, plane{};
        bool show{};
        bool operator==(const Row&) const = default;
    };
    std::vector<Row> rows;
    explicit Visibility(const Document& d) {
        for (auto& layer : d.data.layers) {
            auto owner = layer.common.runtime_identity;
            rows.push_back({owner, 0, static_cast<bool>(layer.common.flags[1])});
            for (auto& p : layer.planes)
                rows.push_back({owner, p.common.runtime_identity, static_cast<bool>(p.common.flags[1])});
        }
    }
    void exchange(App& a, std::uint64_t undone_display) {
        auto& d = *a.project.active().document;
        Visibility current(d);
        if (rows.size() != current.rows.size())
            throw std::runtime_error("history.unavailable");
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (current.rows[i].layer != rows[i].layer || current.rows[i].plane != rows[i].plane)
                throw std::runtime_error("history.unavailable");
        std::size_t at = 0;
        for (std::size_t i = 0; i < d.data.layers.size(); ++i) {
            d.set_visibility(i, {}, rows.at(at++).show);
            for (std::size_t j = 0; j < d.data.layers[i].planes.size(); ++j)
                d.set_visibility(i, j, rows.at(at++).show);
        }
        rows.swap(current.rows);
        if (undone_display && a.recording)
            a.recording->observe(a.project.active(), true, undone_display);
        a.resolve_tool();
        a.refresh();
    }
};

}  // namespace

struct EditObservers {
    struct Lights {
        std::vector<Reference> shared;
        std::map<DrawingId, std::vector<Reference>> local;
        std::map<DrawingId, WorkingSheet> working;
        bool following{};
        unsigned opacity{};
        LightDisplay display;
        bool operator==(const Lights&) const = default;
    };
    static Lights lights(const Project& p) {
        return {p.manual_, p.local_, p.working_, p.follow_, p.table_opacity_, p.display_};
    }
    static void exchange_lights(App& app, Lights& state) {
        auto& p = app.project;
        for (const auto& ref : state.shared)
            (void)p.drawing(ref.id);
        for (const auto& [id, list] : state.local) {
            (void)p.drawing(id);
            for (const auto& ref : list)
                (void)p.drawing(ref.id);
        }
        const bool moving = app.free_transform && app.free_transform->lighting() && !app.free_transform->placement;
        if (moving)
            app.cancel_transform();
        p.manual_.swap(state.shared);
        p.local_.swap(state.local);
        p.working_.swap(state.working);
        std::swap(p.follow_, state.following);
        std::swap(p.table_opacity_, state.opacity);
        std::swap(p.display_, state.display);
        p.cleared_tables_.reset();
        ++p.light_revision_;
        app.forget_light_checks();
        app.refresh_light();
        if (moving && app.can_move_reference())
            app.begin_transform(true);
    }
    static void exchange_media(App& app, std::vector<MediaClip>& tracks) {
        auto& media = app.project.media();
        const bool moving = app.free_transform && app.free_transform->placement &&
                            app.free_transform->placement->target.kind == ReferenceTarget::Kind::Video;
        if (moving)
            app.cancel_transform();
        auto copy = media;
        copy.tracks_ = tracks;
        ++copy.generation_;
        copy.refresh();
        tracks = std::move(media.tracks_);
        media = std::move(copy);
        app.video_frame.reset();
        app.pending_video.reset();
        app.clear_exposures();
        app.composition.clear();
        app.refresh();
    }
    std::uint64_t serial{};
    DrawingId active{};
    std::size_t frame{};
    std::optional<Layout> layout;
    LightVersion light_stamp;
    Lights light;
    bool initialized{};
    std::uint64_t media_revision{};
    std::vector<MediaClip> clips;
    std::optional<TrackMix> mix;
    std::shared_ptr<InputSnapshot> input;
    bool loaded_brushes{};
    std::optional<Visibility> visibility;
    std::uint64_t art_generation{}, art_step{};
    std::size_t timeline{};
    std::uint64_t sheet_revision{}, version_revision{}, display_revision{};
    std::vector<FilmVersion> versions;
    TrackRoles roles;
    decltype(Project::displays_) displays;
    void observe_tools(App& app, bool reset) {
        const bool ready = app.brush_book.ready;
        const bool dirty = std::exchange(app.tool_history_dirty, false);
        if (!app.edits.accepts(Kind::Tools))
            return;
        if (reset || !input || ready != loaded_brushes || dirty) {
            auto next = std::make_shared<InputSnapshot>(app);
            if (!reset && dirty && input && ready == loaded_brushes && input->different(*next)) {
                app.edits.add(Kind::Tools, {},
                              [prior = input](App& app, bool) { prior->exchange(app, false, true, true); });
            }
            input = std::move(next);
            loaded_brushes = ready;
        }
    }
    void timeline_changes(App& app, bool start, EditScope cut) {
        auto& p = app.project;
        const auto page = p.current_timeline();
        auto score = p.sheet();
        if (!score || !app.edits.accepts(Kind::Timeline))
            return;
        start |= timeline != page;
        const auto revision = score->content_revision();
        if (!start && revision > sheet_revision && score->can_undo()) {
            std::vector<std::pair<std::uint64_t, std::uint64_t>> changes;
            auto after = revision;
            while (after != sheet_revision) {
                auto before = score->undo_revision(changes.size());
                if (!before || *before >= after || *before < sheet_revision)
                    break;
                changes.emplace_back(*before, after);
                after = *before;
            }
            for (auto it = changes.rbegin(); it != changes.rend(); ++it)
                app.edits.add(Kind::Timeline, {cut.project, 0, page},
                              [page, revision = it->second, before = it->first](App& a, bool redo) {
                                  auto* sheet = a.project.sheet();
                                  if (!sheet || a.project.current_timeline() != page ||
                                      sheet->content_revision() != (redo ? before : revision) ||
                                      (redo ? !sheet->can_redo() : !sheet->can_undo()))
                                      throw std::runtime_error("history.unavailable");
                                  a.sheet_history(redo);
                                  if (sheet->content_revision() != (redo ? revision : before))
                                      throw std::runtime_error("history.unavailable");
                              });
        }
        sheet_revision = revision;
        timeline = page;
        if (start || version_revision != p.version_revision()) {
            if (!start && (versions != p.versions_ || roles != p.track_roles_)) {
                app.edits.add(Kind::Timeline, cut,
                              [prior = std::move(versions), tracks = std::move(roles)](App& a, bool) mutable {
                                  for (const auto& v : prior) {
                                      (void)a.project.drawing(v.owner);
                                      (void)a.project.drawing(v.image);
                                  }
                                  prior.swap(a.project.versions_);
                                  tracks.swap(a.project.track_roles_);
                                  a.project.versions_changed();
                                  a.clear_exposures();
                                  a.refresh();
                              });
            }
            version_revision = p.version_revision();
            versions = p.versions_;
            roles = p.track_roles_;
        }
    }
    void collect(App& app, bool reset) {
        auto& history = app.edits;
        auto& p = app.project;
        const auto id = p.active_id();
        const EditScope cut{app.project_serial};
        const bool start = reset || !initialized || serial != cut.project;
        if (id)
            history.observe(cut.project, p.active(), start);
        const bool navigation = start || id != active || frame != app.frame || timeline != p.current_timeline();
        const bool timing_edit = p.sheet() && sheet_revision != p.sheet()->content_revision();
        observe_tools(app, start);
        timeline_changes(app, start, cut);
        timeline = p.current_timeline();
        if (p.sheet())
            sheet_revision = p.sheet()->content_revision();
        if (history.accepts(Kind::Display) && id) {
            const auto& d = *p.active().document;
            if (navigation || art_generation != d.state_generation()) {
                Visibility next(d);
                if (!navigation && visibility && art_step == d.history_revision() && !d.has_floating_selection() &&
                    visibility->rows != next.rows) {
                    history.add(
                        Kind::Display, {cut.project, id},
                        [value = std::move(*visibility), applied = d.state_generation()](App& app, bool redo) mutable {
                            value.exchange(app, redo ? 0 : applied);
                            if (redo)
                                applied = app.project.active().document->state_generation();
                        });
                }
                art_generation = d.state_generation();
                art_step = d.history_revision();
                visibility = std::move(next);
            }
            const auto revision = p.display_revision();
            if (start || revision != display_revision) {
                if (!navigation && !timing_edit && displays != p.displays_) {
                    history.add(Kind::Display, {cut.project, 0, timeline},
                                [prior = std::move(displays)](App& a, bool) mutable {
                                    prior.swap(a.project.displays_);
                                    ++a.project.display_epoch_;
                                    a.clear_exposures();
                                    a.refresh();
                                });
                }
                display_revision = revision;
                displays = p.displays_;
            }
        }
        if (history.accepts(Kind::Light) && (navigation || light_stamp != p.light_version())) {
            auto next = lights(p);
            if (!navigation && light != next && !app.preview_source && !app.paging_source) {
                history.add(Kind::Light, cut,
                            [prior = std::move(light)](App& target, bool) mutable { exchange_lights(target, prior); });
            }
            light = std::move(next);
            light_stamp = p.light_version();
        }
        if (history.accepts(Kind::Material) && (start || media_revision != p.media().revision())) {
            const auto& next = p.media().all_tracks();
            if (!start && clips != next) {
                history.add(Kind::Material, cut,
                            [prior = std::move(clips)](App& target, bool) mutable { exchange_media(target, prior); });
            }
            clips = next;
            media_revision = p.media().revision();
        }
        if (history.accepts(Kind::Display) && (start || mix != app.track_mix)) {
            if (!start) {
                history.add(Kind::Display, cut, [prior = mix](App& target, bool) mutable {
                    target.track_mix.swap(prior);
                    ++target.stage_epoch;
                    target.clear_exposures();
                    target.composition.clear();
                    target.refresh();
                    target.home.remember_drawing(target);
                });
            }
            mix = app.track_mix;
        }
        auto& now = app.panels.layout;
        if (history.accepts(Kind::Panels) || history.accepts(Kind::Orbs)) {
            const bool baseline =
                reset || !layout || app.panels.replaced || layout->liquid != now.liquid || app.panels.manager;
            const bool dock = !baseline && !same_dock(*layout, now);
            const bool orbs = !baseline && !same_orbs(*layout, now);
            if (dock && history.accepts(Kind::Panels))
                history.add(Kind::Panels, {},
                            [prior = *layout](App& target, bool) mutable { restore_layout(target, prior, false); });
            if (orbs && history.accepts(Kind::Orbs))
                history.add(Kind::Orbs, {},
                            [prior = *layout](App& target, bool) mutable { restore_layout(target, prior, true); });
            if (baseline || dock || orbs)
                layout = now;
        }
        active = id;
        frame = app.frame;
        serial = cut.project;
        initialized = true;
    }
};
std::function<void()> App::input_checkpoint(EditKind kind, bool persist) {
    if (!edits.accepts(kind))
        return {};
    auto prior = std::make_shared<InputSnapshot>(*this);
    return [this, prior, kind, persist] {
        InputSnapshot next(*this);
        const bool keyboard = kind == EditKind::Bindings;
        const bool groups = prior->different(next);
        if (groups || (keyboard && bindings(prior->keys) != bindings(next.keys))) {
            edits.add(kind, {}, [prior, persist, keyboard, groups](App& a, bool) {
                prior->exchange(a, keyboard, groups, persist);
            });
        }
        if (observers)
            observers->input = std::make_shared<InputSnapshot>(std::move(next));
        tool_history_dirty = false;
    };
}
void App::reset_history_observers() {
    if (!edits.active()) {
        observers.reset();
        return;
    }
    observers = std::make_shared<EditObservers>();
    observers->collect(*this, true);
}
void App::observe_edits() {
    if (!edits.active() || !window || !project_serial || home.visible || dialog || modal_settings || environment_edit ||
        panels.drag || liquid.contact || liquid.navigation || popup_view || playing || motion || gesture ||
        helper_drag || dragging || scene().captured() || file_view.writing.valid() ||
        (free_transform && (free_transform->drag || free_transform->adjusting)))
        return;
    if (!observers)
        reset_history_observers();
    else
        observers->collect(*this, false);
}
std::function<void()> App::environment_checkpoint(SettingsChoice choice) {
    if (choice == Choice::Discard ||
        (!edits.accepts(Kind::Environment) && !preferences_.history.accepts(Kind::Environment)))
        return {};
    auto previous = std::make_shared<EnvironmentState>(*this);
    return [this, previous, choice] {
        if (edits.accepts(Kind::Environment) && previous->changed(*this)) {
            edits.add(Kind::Environment, {},
                      [previous, save = choice == Choice::Save](App& app, bool) { previous->exchange(app, save); });
        }
    };
}
void App::remember_preferences(const Preferences& before, SettingsArea area, SettingsChoice choice) {
    const auto kind = area == Area::ToolOptions ? Kind::Tools : Kind::Environment;
    if (!edits.accepts(kind) || choice == Choice::Discard)
        return;
    auto previous = before;
    previous.history = preferences_.history;
    if (area == Area::Environment && previous.same_environment(preferences_))
        return;
    edits.add(kind, {}, [area, choice, previous = std::move(previous)](App& app, bool) mutable {
        auto next = app.preferences_;
        next.restore(area, previous);
        next.history = app.preferences_.history;
        if (auto it = previous.held.find(area); it != previous.held.end())
            next.held[area] = it->second;
        else
            next.held.erase(area);
        if (choice == Choice::Save && !app.opts.settings.empty() && !app.settings_error)
            next.save(app.opts.settings);
        auto restore = app.preferences_;
        app.apply_live_preferences(std::move(next));
        previous = std::move(restore);
        if (app.preferences_.held.contains(area))
            app.temporary_settings.insert(area);
        else
            app.temporary_settings.erase(area);
        if (area == Area::Environment) {
            app.appearance = app.preferences_.appearance;
            if (app.appearance.background.empty())
                app.wallpaper = {};
            else if (previous.appearance.background != app.appearance.background)
                app.load_background(app.opts.settings.parent_path() / path_of(app.appearance.background), true);
        }
    });
}
void App::history_settings(ui::Rect r) {
    constexpr ui::Id body = 38901;
    const auto w = r.w - 44;
    auto& options = preferences_.history;
    put({body, SettingsBody, ui::Kind::Group, {17, 57, r.w - 27, r.h - 126}});
    const auto half = (w - 8) / 2;
    glass_toggle(38902, body, {0, 0, std::min(264.f, w), 35}, tr("history.enabled"), options.enabled, [this] {
        preferences_.history.enabled = !preferences_.history.enabled;
        rebuild = true;
    });
    auto group = [this](bool all) {
        preferences_.history.classes = all ? HistoryOptions::all : 0;
        rebuild = true;
    };
    button(
        38903, body, {0, 44, half, 30}, tr("drawing_tools.select_all"), [group] { group(true); }, false,
        options.enabled);
    button(
        38904, body, {half + 8, 44, half, 30}, tr("history.none"), [group] { group(false); }, false, options.enabled);
    for (unsigned i = 0; i < HistoryOptions::count; ++i) {
        const auto key = 1u << i;
        glass_toggle(
            38910 + i, body, {(half + 8) * (i % 2), 86.f + 38 * (i / 2), half, 32}, tr(history_labels[i]),
            static_cast<bool>(options.classes & key),
            [this, key] {
                preferences_.history.classes ^= key;
                rebuild = true;
            },
            options.enabled);
    }
    label(38905, body, {0, 321, w, 26}, tr("history.help"), 12);
    label(38906, body, {0, 347, w, 26}, tr("history.help_files"), 12);
    scene().set_vertical_scroll(body, 378, 0);
}
}  // namespace retas::studio
