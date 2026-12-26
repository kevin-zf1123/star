#include "../diagnostics.hpp"
#include "retas/native_preference_host.hpp"
#include "app.hpp"
#include "../project/labels.hpp"
#include <algorithm>
#include <cmath>
#include <locale>
#include <sstream>
#include <utility>
#include "../../canvas/raster/native_storage.hpp"

namespace retas::studio {
namespace {
// A delivery can retain the entire score while containing artwork from
// only a few folders. Preserve intentional blanks and unresolved numbers in
// a present folder. Only switch away from an absent folder on initial open.
std::optional<Placement> bundled_exposure(const Project& project, Placement initial) {
    const auto& score = project.sheet()->data();
    if (project.drawings().empty() || project.resolve(initial.bank, initial.track, initial.frame))
        return {};
    std::set<FilmTrack> stored;
    for (const auto& d : project.drawings())
        if (!d.pinned)
            stored.insert({d.bank, ascii_lower(d.track)});
    auto present = [&](ScoreBank bank, std::size_t index) {
        auto name = decode_native_preference_text(layers(score, bank).at(index).name, project.encoding());
        if (auto assignment = project.production())
            name = assignment->catalog_track(index, name);
        name = ascii_lower(std::move(name));
        return stored.contains({bank, name}) || stored.contains({std::nullopt, name});
    };
    if (present(initial.bank, initial.track))
        return {};
    std::vector<Placement> candidates;
    for (auto bank : {initial.bank, initial.bank == ScoreBank::Derived ? ScoreBank::Primary : ScoreBank::Derived}) {
        const auto& rows = layers(score, bank);
        for (std::size_t i = 0; i < rows.size(); ++i) {
            if (!rows[i].field || !present(bank, i))
                continue;
            if (project.resolve(bank, i, initial.frame))
                return Placement{bank, i, initial.frame};
            candidates.push_back({bank, i, 0});
        }
    }
    for (auto item : candidates) {
        const auto& cells = layers(score, item.bank)[item.track].cells;
        for (std::size_t frame = 0; frame < cells.size(); ++frame)
            if ((cells[frame].marker & 1) && project.resolve(item.bank, item.track, frame))
                return Placement{item.bank, item.track, frame};
    }
    return {};
}
void capture(const ui::Picture& p, const fs::path& path) {
    auto ppm = ascii("P6\n" + std::to_string(p->width) + " " + std::to_string(p->height) + "\n255\n");
    auto offset = ppm.size();
    ppm.resize(offset + p->rgba.size() / 4 * 3);
    for (std::size_t n = 0; n < p->rgba.size(); n += 4) {
        std::copy_n(p->rgba.data() + n, 3, ppm.data() + offset);
        offset += 3;
    }
    storage_detail::write_new_checked(path, ppm, {});
}
}  // namespace
App::App(Options o)
    : opts(std::move(o)), renderer(opts.worker, opts.threads),
      plugins({[this](retas_context_v1& c) {
                   if (!project.editable() || dialog || opening.valid())
                       return RETAS_DENIED;
                   const auto k = project.key(project.active_id());
                   auto& d = project.active().document->data;
                   const auto* plane = d.active_plane();
                   if (!plane)
                       return RETAS_DENIED;
                   c = {sizeof(c),
                        unsigned(d.dga),
                        k.id,
                        k.generation,
                        d.layers.at(d.current_layer).common.runtime_identity,
                        plane->common.runtime_identity,
                        d.base.width(),
                        d.base.height()};
                   return RETAS_OK;
               },
               [this](unsigned op) { return command(op); },
               [this](const retas_context_v1& c, std::span<const retas_sample_v1> samples, std::uint64_t color,
                      double width) {
                   if (gesture || opening.valid())
                       return RETAS_DENIED;
                   std::vector<VectorBrushStrokeSample> path;
                   path.reserve(samples.size());
                   for (auto& p : samples)
                       path.push_back({{p.x, p.y}, p.pressure});
                   auto pen = options.pen;
                   pen.width_px = int(std::round(width));
                   if (project.stroke({c.drawing, c.generation}, pen, color, path))
                       request_shadow();
                   refresh();
                   return RETAS_OK;
               },
#ifndef RETAS_MOBILE
               [this](const PluginCaller& c, const star::Packet& p) { return sdk_request(c, p); },
               [this](std::uint64_t activation) { sdk_unload(activation); }
#else
               {},
               {}
#endif
              },
              opts.worker.parent_path() /
#ifdef _WIN32
                  "retas_extension_host.exe"
#else
                  "retas_extension_host"
#endif
      ) {
#ifndef RETAS_MOBILE
    if (opts.sdk_endpoint.port)
        sdk_endpoint = std::make_unique<sdk::Endpoint>(std::move(opts.sdk_endpoint));
#endif
    if (!opts.open.decode_reference)
        opts.open.decode_reference = media::reference_document;
    if (!opts.open.decode_picture)
        opts.open.decode_picture = media::editable_document;
    if (opts.threads)
        opts.open.load_threads = opts.threads;
    if (!opts.settings.empty()) {
        try {
            preferences_ = Preferences::read(opts.settings);
        } catch (const std::exception&) {
            settings_error = true;
        }
    }
    if (opts.settings_unavailable)
        settings_error = true;
    appearance = preferences_.appearance;
    edits.configure(preferences_.history);
    if (opts.cpu_exposures)
        preferences_.gpu_exposures = false;
    if (opts.compatibility) {
        preferences_.film_cache = false;
        preferences_.exposure_cache = 0;
        preferences_.cache_policy.disk = false;
        preferences_.cache_policy.all_tracks = false;
        preferences_.cache_policy.lookahead = 0;
        preferences_.placement = GlassPlacement::Off;
        preferences_.keep_all_previews = false;
        preferences_.all_tracks = false;
    }
    diagnostics::note(settings_error ? "profile.defaults" : "profile.ready");
    diagnostics::note(preferences_.gpu_exposures ? "exposures.gpu.enabled" : "exposures.cpu");
    start_translations();
    vertical = opts.vertical || preferences_.vertical;
    timing_edit = preferences_.timeline_edits;
    solo_track = preferences_.timeline_solo;
    if (opts.inspect)
        preferred_tool = Tool::Inspect;
    options.physical_width = preferences_.physical_width;
    options.live_antialias = preferences_.live_antialias && preferences_.canvas_antialias;
    options.pen.width_px = 4;
    options.pen.input_platform = opts.platform;
    options.brush.width_px = 15;
    options.eraser.width_px = 18;
    options.color = pack_ink(drawing_colors.front());
    try {
        auto path = binding_path();
        keys = InputProfile::read(!path.empty() && fs::is_regular_file(path) ? path : opts.input, options);
    } catch (const std::exception&) {
        input_error = true;
        try {
            keys = InputProfile::read(opts.input, options);
        } catch (const std::exception&) {
            keys = InputProfile::read({}, options);
        }
    }
    start_brushes();
    if (!opts.settings.empty() && !settings_error)
        try {
            panels.saved = Layouts::read(opts.settings);
        } catch (const std::exception&) {
            panels.saved.damaged = true;
        }
    edits.select_workspace(panels.saved.selected);
    panels.layout = panels.saved.session ? *panels.saved.session : StudioLayout::standard(vertical);
    if (panels.saved.read_options.units && panels.layout.metric)
        options.physical_width = preferences_.physical_width = *panels.layout.metric;
#ifdef RETAS_MOBILE
    if (!panels.saved.session)
        panels.layout.liquid = true;
#endif
    if (opts.compact)
        panels.layout.liquid = true;
    if (panels.layout.liquid)
        panels.layout.seed_orbs();
    if (opts.vertical && panels.saved.session)
        panels.layout.move_timeline(true);
    if (auto id = panels.layout.first(Panel::Timing))
        vertical = panels.layout.panels.at(id).vertical;
    if (!opts.plugins.empty()) {
        plugins.scan(opts.plugins);
        if (!opts.activate.empty()) {
            auto entries = plugins.entries();
            auto found = std::ranges::find(entries, opts.activate, &PluginInfo::id);
            if (found == entries.end())
                throw std::invalid_argument("Unknown plugin");
            plugins.enable(opts.activate, found->abi == RETAS_ABI_V1 ? 7u : opts.plugin_grants,
                           opts.trusted_plugin ? PluginMode::TrustedInProcess : PluginMode::SeparateProcess);
        }
    }
}
void App::initialize_window(ui::Window& win) {
    window = &win;
    win.on_shutdown([this] {
        clear_cursor();
        resize_pointers.reset();
        gesture.reset();
        strokes.shutdown();
        // A background mix may own an SDL Vulkan or Metal device. End every
        // queue, including detached and retiring projects, while video and
        // the native window are still valid. Do not wait for a UI callback.
        masks.cancel.request_stop();
        for (auto& [_, other] : parked)
            other.masks.cancel.request_stop();
        motion_cancel.request_stop();
        for (auto& [_, other] : parked)
            other.motion_cancel.request_stop();
        if (warming.valid())
            warming.wait();
        for (auto& [_, other] : parked)
            if (other.warming.valid())
                other.warming.wait();
        if (retiring.valid())
            retiring.wait();
        if (background_job.valid())
            background_job.wait();
        if (background_blur.valid())
            background_blur.wait();
        if (layer_tiles.pending.valid())
            layer_tiles.pending.wait();
    });
    if (!opts.settings.empty()) {
        gallery.start(fs::absolute(opts.settings).parent_path());
        try {
            picture_rules.load(opts.settings);
        } catch (const std::exception&) {
            message(tr("reference.library_error"));
        }
    }
    if (!opts.settings.empty() && opts.capture.empty() && !opts.demo)
        home.start(opts.settings, session_path());
    renderer.on_result(win.waker());
    configure_cache();
    scene().set_theme(opts.light || preferences_.light ? ui::Theme::Light : ui::Theme::Dark);
    if (!appearance.background.empty() && !opts.settings.empty())
        load_background(fs::absolute(opts.settings).parent_path() / path_of(appearance.background), true);
    scene().prefer_pen(true);
    touch_policy(preferences_.liquid.touch);
    scene().on_input([this](const ui::Event& event) {
        if (command_input(event))
            return true;
        using Input = ui::Input;
        // A tablet gesture can end as a mouse release followed by a hover.
        // Retire only the orphaned view drag, before Scene rejects the next
        // press during capture. Never use a Space release to end a live pen.
        if (dragging && !gesture && !helper_drag &&
            (navigation == Navigation::Pan || navigation == Navigation::Zoom || navigation == Navigation::Rotate)) {
            const bool pen = navigation_device == ui::Device::Pen || navigation_device == ui::Device::Eraser;
            const bool owner = event.pointer == navigation_pointer && event.surface == navigation_surface &&
                               (event.device == navigation_device ||
                                (pen && (event.device == ui::Device::Pen || event.device == ui::Device::Eraser)));
            const bool hover = pen && owner && event.type == Input::Move && !event.pressed && !event.pen_packet &&
                               !event.buttons && event.pressure == 0;
            if (hover || (owner && event.type == Input::Down) || event.type == Input::WindowBlur ||
                (event.type == Input::Down && !scene().captured())) {
                if (scene().captured() == Canvas)
                    scene().cancel_capture();
                dragging = false;
                navigation = Navigation::None;
                cursor_dirty = true;
            }
        }
        if (event.type == Input::WindowBlur || home.visible || motion || playing || opening.valid())
            work_clock = {};
        else if (project_serial && !scene().modal() && !dialog &&
                 (event.type == Input::Down || event.type == Input::Up || event.type == Input::KeyDown ||
                  (event.type == Input::Move && (gesture || helper_drag || dragging)) || event.type == Input::Magnify ||
                  event.type == Input::Rotate || event.type == Input::Pan)) {
            project.add_work_time(work_clock.activity(project_serial, Clock::now()));
        }
        if (event.type == Input::Leave || event.type == Input::WindowBlur || event.type == Input::Cancel ||
            (event.device == ui::Device::Touch && event.type == Input::Up))
            view_pointer.reset();
        else if (event.type == Input::Down || event.type == Input::Move || event.type == Input::PenAxis ||
                 event.type == Input::Up || event.type == Input::Wheel || event.type == Input::Magnify ||
                 event.type == Input::Pan || event.type == Input::Rotate || event.type == Input::SmartMagnify) {
            view_pointer = event.position;
            pointer_surface = event.surface;
        }
        if (liquid.reveal && (event.type == ui::Input::Down || event.type == ui::Input::WindowBlur ||
                              event.type == ui::Input::KeyDown || event.type == ui::Input::Wheel)) {
            liquid.reveal.reset();
            scene().invalidate_surface(0);
        }
        if (event.type == Input::Down || event.type == Input::WindowBlur)
            rotate_shortcut.reset();
        if (event.type == Input::Down || event.type == Input::Cancel || event.type == Input::WindowBlur ||
            event.type == Input::Pan || event.type == Input::Wheel || event.type == Input::Magnify ||
            event.type == Input::Rotate || event.type == Input::SmartMagnify)
            space_playback.reset();
        if (event.type == ui::Input::WindowBlur) {
            layer_read.input.clear();
            clear_cursor();
            home.version.hover(false);
        }
        // A relayout while the pointer is still over the title (for example
        // when recent projects arrive) clears Scene's old hover target.
        if (home.visible && home.version.hovered &&
            (event.type == ui::Input::Move || event.type == ui::Input::PenAxis || event.type == ui::Input::Down ||
             event.type == ui::Input::Up) &&
            (event.device == ui::Device::Touch || scene().hit(event.position, event.surface) != HomeVersion::brand))
            home.version.hover(false);
        if (workspace_swipe(event))
            return true;
        if (edge_contact(event) || modifier_contact(event))
            return true;
        // Native hosts can route key-up straight to a popup or text field
        // if it gained focus while the user held a drawing modifier.
        if (event.type == ui::Input::WindowBlur || (event.type == ui::Input::KeyUp && event.key == ui::Key::Space)) {
            space_held = false;
            space_playback.reset();
        }
        // The window routes modal keystrokes directly to the scene, even
        // when no editor control has focus after a layout change.
        if (shortcuts_open && key_capture(event))
            return true;
        // The platform gives modals directly to Scene, bypassing the canvas
        // shortcut callback. Only route an unclaimed stage adjustment here.
        if (stage_editor && scene().modal() == StageTool && event.type == Input::KeyDown &&
            event.key >= ui::Key::Left && event.key <= ui::Key::Down && keyboard(event))
            return true;
        if (event.type == Input::WindowBlur || event.type == Input::WindowFocus) {
            // The scene owns focus and pointer capture. Do not put a focus change
            // behind deferred drawing work or give a modal picker a chance to eat it.
            if (event.type == Input::WindowBlur) {
                if (liquid.picking)
                    toggle_auto_pick();
                if (hover_picker)
                    end_hover(false);
            }
            return false;
        }
        if (hover_picker && event.device != ui::Device::Keyboard && hover_input(event))
            return true;
        if (alignment && event.type == ui::Input::KeyDown && event.key == ui::Key::Return && !scene().popup() &&
            alignment->ready() && !alignment->drag) {
            commit_alignment();
            return true;
        }
        if (defer_layer_input(event, false))
            return true;
        if (!releasing() && !(shadow_waits_for_input() &&
                              (!deferred.empty() || (event.type == ui::Input::Down &&
                                                     scene().hit(event.position, event.surface) == Canvas)))) {
            if ((event.type == Input::Down || event.type == Input::Wheel || event.type == Input::Pan ||
                 event.type == Input::Context || event.type == Input::Magnify || event.type == Input::SmartMagnify ||
                 event.type == Input::Rotate) &&
                !scene().captured() && !scene().modal() && !scene().popup() && !gesture && !opening.valid() &&
                !dialog) {
                auto hit = scene().hit(event.position, event.surface);
                const auto passive = passive_documents.find(hit);
                if (passive != passive_documents.end() || linked_widgets.contains(hit)) {
                    const auto target = passive != passive_documents.end() ? passive->second : linked_view;
                    focus_document(target);
                    // Re-hit the same pointer packet against the newly focused
                    // controls. A pen-down must never be consumed just for focus.
                    if (active_view == target) {
                        rebuild = false;
                        layout();
                    }
                }
            }
            return false;
        }
        deferred.emplace_back([this, event] { scene().dispatch(event); });
        return true;
    });
    scene().on_multi_tap([this](unsigned contacts) { finger_tap(contacts); });
    scene().on_touch_gesture([this](const auto& g) { return touch_gesture(g); });
    scene().set_glass(preferences_.glass);
}
void App::load(Project incoming, bool recent_position) {
#ifndef RETAS_MOBILE
    sdk_finish_filter(false);
    sdk_timing.reset();
    sdk_form.reset();
#endif
    close_filters(false);
    image_export.reset();
    space_playback.reset();
    cancel_canvas_size();
    guide_start.reset();
    liquid.pages = {};
    liquid.modifiers = {};
    liquid.picking = false;
    color_sweep.reset();
    cancel_transform();
    diagnostic_frames = 0;
    diagnostic_image = diagnostic_exposure = false;
    diagnostics::note("project.decoded");
    home.visible = false;
    const auto previous_serial = project_serial;
    if (previous_serial) {
        edits.leave(previous_serial);
        if (frames)
            frames->forget_project(project);
        if (!parked.empty())
            renderer.discard_pending(project);
    }
    paint_history.reset();
    size_preview = {};
    history.replace(project, incoming);
    autosave.observed.reset();
    autosave.check_edit = true;
    autosave.due = Clock::now() + std::chrono::seconds(preferences_.every_step ? 60 : preferences_.autosave_seconds);
    autosave.suspended = false;
    translations().poll();
    std::size_t initial_track = 0, initial_frame = 0;
    auto initial_bank = ScoreBank::Derived;
    incoming.set_light_defaults(preferences_.table.through_on_flip, preferences_.onion_steps);
    incoming.set_paper_alignment(preferences_.paper_alignment);
    incoming.set_original_opacity(preferences_.table.original_opacity());
    auto restored =
        recent_position && !opts.startup_check && opts.capture.empty() ? home.restore_drawing(incoming) : std::nullopt;
    if (restored) {
        initial_track = restored->column;
        initial_frame = restored->frame;
        initial_bank = restored->bank;
    } else if (auto* s = incoming.sheet()) {
        initial_bank = incoming.timeline_info(incoming.current_timeline()).bank;
        initial_track = std::size_t(s->data().general.current_layer);
        initial_frame = std::size_t(s->data().general.current_frame);
        const auto other = initial_bank == ScoreBank::Primary ? ScoreBank::Derived : ScoreBank::Primary;
        if (!held_label(s->data(), initial_bank, initial_track, initial_frame, incoming.encoding()) &&
            incoming.resolve(other, initial_track, initial_frame))
            initial_bank = other;
        // A sheet can be saved on an unused column. Keep deliberate blanks
        // inside a populated track, but make a playable track active when
        // the stored column has no exposure at all.
        const auto& rows = layers(s->data(), initial_bank);
        auto populated = [](const auto& row) {
            return row.field && std::ranges::any_of(row.cells, [](auto& cell) { return cell.marker & 1; });
        };
        if (!populated(rows.at(initial_track))) {
            auto replacement = std::ranges::find_if(rows, populated);
            for (std::size_t row = 0; row < rows.size(); ++row) {
                if (rows[row].field && incoming.resolve(initial_bank, row, initial_frame)) {
                    replacement = rows.begin() + row;
                    break;
                }
            }
            if (replacement != rows.end())
                initial_track = std::size_t(replacement - rows.begin());
        }
        if (auto ready = bundled_exposure(incoming, {initial_bank, initial_track, initial_frame})) {
            initial_bank = ready->bank;
            initial_track = ready->track;
            initial_frame = ready->frame;
        }
        incoming.seek(initial_bank, initial_track, initial_frame);
    }
    cancel();
    strokes.discard_prepared();
    cut.page = CutPage::None;
    detach_reference_views();
    // Old film-strip paint callbacks capture drawing IDs. Detach them before
    // replacing the project, including when a load completes between frames.
    capture_scrolls();
    close_popup_panel();
    scene().clear();
    file_view = {};
    revisions = {};
    art_checks.clear();
    whole_transform = false;
    browsers.clear();
    browser_editor.reset();
    xview = SheetView{};
    panels.layout.reset_pages();
    panels.drag.reset();
    liquid.contact.reset();
    liquid.tap.reset();
    liquid.ring.reset();
    liquid.menu = liquid.settings = liquid.fold_edges = false;
    liquid.recalled = 0;
    liquid.reveal_contact.reset();
    liquid.navigation.reset();
    liquid.before_fit.reset();
    liquid.pending_pencil = false;
    panels.manager = false;
    panels.menu_view = 0;
    subview.reset();
    selected_light = ReferenceScope::Drawing;
    all_opacity = false;
    light_editor.reset();
    alignment.reset();
    forget_light_checks();
    reference_to_move = 0;
    edit_draft.reset();
    paging_source.reset();
    preview_source.reset();
    held_digit.reset();
    preview_key.reset();
    preview_modifiers = 0;
    pending_return = false;
    motion_stop();
    onion_side = 0;
    motion_options = timing_options = false;
    stage_selector.reset();
    stage_editor.reset();
    stage_cache = {};
    workspace_cache = {};
    stage_display.clear();
    track_popover.reset();
    track_mix.reset();
    clear_exposures();
    work_notice.clear();
    saved_drawings = 0;
    clear_write_error();
    preloaded_at.reset();
    playback = {};
    playback_slot = 0;
    preset_pages.clear();
    playing_preset.reset();
    motion_selection = motion_draft = {};
    track_buttons.clear();
    active_timeline = 0;
    timeline_focus = false;
    timeline_touch.reset();
    media_drag.reset();
    timeline_selection.clear();
    grid_drag.reset();
    draft_row.reset();
    replace_exposures.reset();
    film_assignment.reset();
    media_selection = 0;
    media_open = false;
    video_frame.reset();
    pending_video.reset();
    media_error.clear();
    motion = false;
    angle = 0;
    flip_x = flip_y = false;
    paper = {};
    main_frame = {};
    group_paper_cache.clear();
    preview_paper.reset();
    last_fit_scale = 0;
    if (parked.empty())
        renderer.discard_pending();
    cache.clear();
    requested.clear();
    prepared.clear();
    assembled.reset();
    composition.clear();
    selection_mask.reset();
    applied_transform.reset();
    line_highlight.reset();
    selection_damage = {};
    inspection.reset();
    selection.clear();
    film_multiple = false;
    shortcuts_open = false;
    key_editor.reset();
    fill_dialog.reset();
    command_ui = {};
    modal_settings = modal_plugins = modal_controls = modal_report = modal_assignment = modal_mapping = false;
    candidate.reset();
    trust_request.reset();
    modal_references = modal_previews = false;
    reference_start = 0;
    guides.clear();
    guide_start.reset();
    clone_anchors.clear();
    clone_origins.clear();
    project_serial = ++next_serial;
#ifndef RETAS_MOBILE
    sdk_session.reset();
#endif
    placeholder = false;
    recovery_key = Production::new_id();
    draft.reset();
    report = {};
    modal_color = false;
    temporary_color.reset();
    temporary_playback.reset();
    timing_edit_start.reset();
    closed_tabs.clear();
    mask_picker.reset();
    masks.cancel.request_stop();
    masks = {};
    masks.inspect(incoming);
    project = std::move(incoming);
    restore_local_media(project);
    reset_history_observers();
    attach_recording(*this);
    if (frames) {
        frames->register_project(project);
        frames->working_set(project, preferences_.keep_all_previews);
        if (previous_serial)
            frames->release_unused();
    }
    profile = project.metadata().color();
    display_changed();
    zoom = 1;
    pan = {};
    playing = false;
    unbound = restored && restored->unbound;
    if (restored)
        draft_row = restored->draft;
    range_begin = 0;
    range_end = project.sheet() ? std::size_t(project.frame_count() - 1) : 0;
    track = initial_track;
    frame = initial_frame;
    bank = initial_bank;
    both_banks = restored && restored->both_banks;
    if (auto* play = home.playback(project)) {
        set_playback_settings(*play);
        if (auto view = playback_timeline())
            panels.layout.panels.at(view).play_visible = play->visible;
    }
    if (!project.active_id()) {
        if (project.has_sheet_view())
            toggle_sheet();
        else if (ProjectFiles::available(project))
            file_view.open = true;
    }
    if (project.active_id() && !project.blank() && !xview.open)
        project.edit_picture(project.active_id());
    resolve_tool();
    if (project.editable() && !xview.open)
        strokes.prime(project, options.live_antialias);
    if (project.active_id()) {
        update_caption();
        request(project.active_id(), true);
    }
    if (project.production_notice().empty())
        message(std::to_string(project.drawings().size()) + tr("app.drawings_loaded_into_memory"),
                !project.root().empty());
    else
        message(tr("app.project_loaded_without_ats") + project.production_notice());
    if (project.blank())
        offer_mapping();
    if (project.media().incomplete())
        message(tr("clip.mediaPartial"));
    if (!project.metadata().error().empty())
        message(tr("icc.unreadable") + project.metadata().error());
    if (std::ranges::any_of(project.drawings(), &Drawing::ink_mismatch))
        message(tr("brush.stale"));
    if (input_error)
        message(tr("app.could_not_read_shortcuts_using_defaults"));
    if (panels.saved.damaged)
        message(tr("app.some_layouts_could_not_be_opened_valid_layouts"));
    if (settings_error)
        message(tr("app.could_not_read_preferences_using_defaults"));
    if (previous_serial)
        for (auto& [_, position] : documents)
            if (position.serial == previous_serial)
                position = live_position();
    diagnostics::note("project.in-memory");
    remember_document();
    remember_recent(true);
    rebuild = true;
}
void App::open(fs::path path, std::shared_ptr<void> lease, CanvasTarget target, std::shared_ptr<StarPackage> member,
               std::uint64_t owner) {
    if (path.empty() || opening.valid())
        return;
    if (gesture || helper_drag || dragging || autosave.quit)
        return;
    if (file_view.standalone) {
        if (!file_view.pending.empty())
            return;
        show_files(false);
    }
    if (ascii_lower(utf8(path.extension())) == ".sut") {
        if (!project_serial && !home.visible)
            show_home();
        queue_brush_import(std::move(path), std::move(lease));
        return;
    }
    if (auto ext = ascii_lower(utf8(path.extension())); ext == ".rcc" || ext == ".ccf") {
        chart_file(false, std::move(path));
        return;
    }
    if (project.sheet() && media_extension(path)) {
        pick_media(std::move(path));
        return;
    }
    std::optional<RootPicture> picture;
    if (owner)
        if (auto* host = session(owner))
            picture = host->project.root_picture(path);
    if (focus_existing(picture ? picture->source : path, target)) {
        home.visible = false;
        rebuild = true;
        return;
    }
    if (motion)
        leave_motion();
    cancel();
    playing = false;
    message(tr("app.opening_project"));
    opening_target = target;
    opening_owner = picture ? owner : 0;
    opening = std::async(std::launch::async, [path = std::move(path), op = opts.open, lease = std::move(lease),
                                              member = std::move(member), picture = std::move(picture)]() mutable {
        std::error_code ec;
        const auto type = fs::status(path, ec);
        if (ec || (!fs::is_regular_file(type) && !fs::is_directory(type)))
            throw std::runtime_error("home.unavailable");
        op.allow_empty_folder = fs::is_directory(type);
        auto document = picture ? Project::read_root_picture(*picture, op) : Project::open(path, op);
        if (member)
            document.bind_member(std::move(member));
        else if (lease)
            document.detach_import(std::move(lease));
        return document;
    });
}
void App::message(std::string text, bool announce) {
    status = std::move(text);
    if (window && panels.layout.liquid && !announce) {
        liquid.toast_until.reset();
        if (scene().contains(LiquidToast))
            scene().remove(LiquidToast);
    }
    if (window && panels.layout.liquid && announce && !status.empty()) {
        liquid.toast_until = Clock::now() + std::chrono::milliseconds(2350);
        if (scene().contains(LiquidToast))
            scene().set_text(LiquidToast, status);
        else
            rebuild = true;
    }
    if (window && scene().contains(Info))
        scene().set_text(Info, status);
}
std::string studio_version() {
    return RETAS_STUDIO_VERSION;
}
std::int64_t App::WorkClock::activity(std::uint64_t owner, Clock::time_point now) {
    const auto gap = now - last;
    const bool active = owner && project == owner && gap > Clock::duration::zero() && gap <= std::chrono::seconds(60);
    project = owner;
    const auto elapsed = active ? std::chrono::duration_cast<std::chrono::milliseconds>(gap).count() : 0;
    last = active ? last + std::chrono::milliseconds(elapsed) : now;
    return elapsed;
}
std::string App::work_duration() const {
    auto n = project.work_time_ms() / 1000;
    auto two = [](auto v) { return (v < 10 ? "0" : "") + std::to_string(v); };
    return two(n / 3600) + ":" + two(n / 60 % 60) + ":" + two(n % 60);
}
std::string App::caption() const {
    auto project_name = project.cut_name();
    if (project_name.empty() && !project.root().empty())
        project_name = utf8(project.root().filename());
    if (project_name.empty())
        project_name = tr("cut.untitled");
    std::string title = std::move(project_name);
    if (project.packed() || ((project.clip_file() || project.spider_file()) && !project.source_path().empty())) {
        const auto archive = utf8(project.source_path().filename());
        title = title == utf8(project.source_path().stem()) ? archive : title + " [" + archive + "]";
    } else if (project.working_cut())
        title += "  ·  " + tr("save.folder");
    if (project.timeline_count() > 1)
        title += "  ·  " + project.timeline_info(project.current_timeline()).name;
    if (!save_error.empty())
        title += "  ·  " + tr("save.notWritten");
    if (file_view.open && !motion)
        title += "  ·  " + tr("files.title");
    else if (xview.open && !motion) {
        title += "  ·  " +
                 (project.sheet_path().empty() ? tr("workspace.timing_sheet") : utf8(project.sheet_path().filename()));
        if (project.timelines_modified())
            title += " *";
    } else if (project.active_id() && !project.blank()) {
        auto& drawing = project.active();
        if (!project.spider_file() || drawing.name != title)
            title += "  ·  " + drawing.name;
        if (drawing.document->modified())
            title += " *";
    } else if (project.sheet())
        title += "  ·  " + tr("commands.blank_exposure");
    if (project.active_id()) {
        auto& base = project.active().document->data.base;
        title += "  ·  " + std::to_string(base.width()) + " × " + std::to_string(base.height()) + " px";
    }
    if (profile.preview && !profile.proof.empty()) {
        try {
            title += "  ·  " + tr("icc.preview") + " " + icc_name(profile.proof);
        } catch (const std::exception&) {
            title += "  ·  " + tr("icc.preview");
        }
    }
    if (project.clip_file() || project.spider_file() || project.folder_project() || project.sheet())
        title += "  ·  " + tr("display.workTime") + " " + work_duration();
    return title + "   —   " + tr("studio.product") + " " RETAS_STUDIO_VERSION;
}
void App::update_caption() {
    // The home screen can open before the asynchronous catalog is ready.
    if (!window || (!project_serial && !home.visible) || translations().language().empty())
        return;
    auto next = home.visible ? tr("studio.product") : caption();
    if (last_caption != next) {
        window->set_title(next);
        last_caption = std::move(next);
    }
}
void App::refresh(bool layout_again, bool repaint) {
    visible_previews_dirty = true;
    if (!motion && !playing && !xview.open && !file_view.open && project.active_id() && !project.blank() &&
        project.active().reference_only)
        project.edit_picture(project.active_id());
    // Remember a settled playback position even if the host later suspends
    // the app. Do not serialize the recent list on every scrub or pen packet.
    if (!home.location.empty() && project_serial && !playing && !motion && !in_light_page())
        home.drawing_due = Clock::now() + std::chrono::milliseconds(650);
    autosave.check_edit = true;
    if (masks.changed(project))
        masks.pending = true;
    if (preferences_.auto_shadow && project.editable() &&
        std::ranges::any_of(project.active().document->data.layers,
                            [](const Layer& item) { return item.runtime_shadow_pending; }))
        request_shadow(false, true);
    if (checked_owner != project.active_id() || project.blank())
        forget_light_checks();
    if (project.active_id()) {
        if (!project.blank() && !xview.open)
            closed_tabs.erase(project.active_id());
        request(project.active_id(), true);
        update_caption();
    }
    rebuild |= layout_again;
    if (repaint && scene().contains(Canvas))
        scene().invalidate(Canvas);
}
std::string App::pen_summary_csv() const {
    // Deliberately omit paths, drawing names, coordinates and pressure values.
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "star,stroke,vendor_id,pen_stabilization,vsync,fullscreen,compact,focus,view_width,view_height,scale,"
           "events,timestamps,hz,queued,consumed,insertions,timer_stamps,sequence_gaps,max_input_interval_ms,"
           "max_delivery_ms,max_queue_ms,max_batch_ms,frames,max_frame_interval_ms,max_submission_ms,"
           "max_drawable_wait_ms,ink_frames,first_ink_ms,max_packet_to_submit_ms,"
           "event_hz,repeated_timestamps,reversed_timestamps,missing_timestamps,"
           "native_samples,native_batches,history_samples,native_hz,batch_hz,presentation_hz\r\n";
    for (std::size_t i = 0; i < pen_reports.size(); ++i) {
        const auto& p = pen_reports[i];
        if (!p.events)
            continue;
        out << RETAS_STUDIO_VERSION << ',' << i + 1 << ',';
        if (p.vendor)
            out << p.vendor;
        out << ',';
        if (p.stabilization >= 0)
            out << p.stabilization;
        out << ',' << p.vsync << ',' << p.fullscreen << ',' << p.compact << ',' << p.focused << ',' << p.view_width
            << ',' << p.view_height << ',' << p.display_scale << ',' << p.events << ',' << p.count << ',';
        if (p.count > 1)
            out << p.hz();
        out << ',' << p.original << ',' << p.consumed << ',' << p.inserted << ',' << p.timers << ',';
        if (p.raw_packets)
            out << p.skipped;
        out << ',';
        if (p.count > 1)
            out << double(p.widest) / 1e6;
        out << ',';
        if (p.timed_delivery)
            out << p.max_input_age;
        out << ',' << p.max_queue << ',' << p.max_stamp << ',' << p.presentations << ',';
        if (p.presentations > 1)
            out << p.max_gap;
        out << ',';
        if (p.presentations)
            out << p.max_submit;
        out << ',';
        if (p.max_drawable > 0)
            out << p.max_drawable;
        out << ',' << p.ink_frames << ',';
        if (p.ink_frames)
            out << p.first_ink_ms;
        out << ',';
        if (p.ink_frames)
            out << p.max_ink_ms;
        out << ',';
        if (p.event_hz())
            out << p.event_hz();
        out << ',' << p.repeated << ',' << p.reversed << ',' << p.missing << ',';
        if (p.native_batches)
            out << p.native_samples << ',' << p.native_batches << ',' << (p.native_samples - p.native_batches);
        else
            out << ",,";
        for (const double rate : {p.native_hz(), p.batch_hz(), p.frame_hz()}) {
            out << ',';
            if (rate)
                out << rate;
        }
        out << "\r\n";
    }
    return out.str();
}

void App::idle() {
    // Publish completed pen work before polling galleries, thumbnails,
    // movies or file scans. An idle pass with no new ink still services
    // those queues, as does a release with deferred actions.
    if (gesture && reporting_pen && computed_packets < submitted_packets && deferred.empty()) {
        const auto previous = computed_packets;
        preview_gesture();
        if (computed_packets > previous && (gesture || trace_completed)) {
            sync_cursor();
            return;
        }
    }
    poll_display();
    poll_blur();
    poll_canvas_size();
    poll_filters();
    poll_image_export();
    if (autosave.media.valid() && autosave.media.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        poll_media_save(preferences_.saved_minimum_width);
        message(last_notice);
        rebuild = true;
    }
    auto& service = translations();
    if (service.poll() && !service.language().empty()) {
        if (!home.visible && (status.empty() || status.find("app.") != std::string::npos))
            message(tr("locale.changed"));
        rebuild = true;
    }
    if (service.language().empty() && service.pending())
        return;
    if (service.language().empty())
        throw std::runtime_error("No usable translation catalogs in the application bundle");
    poll_transform();
    if (home.drawing_due && !gesture && !helper_drag && !dragging && !scene().captured() && !opening.valid() &&
        !home.visible && Clock::now() >= *home.drawing_due) {
        home.drawing_due.reset();
        home.remember_drawing(*this);
    }
    if (home.poll())
        rebuild = true;
    poll_recent();
    poll_join_feedback();
    if (home.visible && scene().contains(HomeVersion::brand) &&
        home.version.advance(Clock::now(), preferences_.liquid.reduce_motion))
        scene().invalidate(HomeVersion::brand);
#ifdef __ANDROID__
    if (picker_workspace)
        poll_image_selection();
#endif
    poll_background();
#ifndef RETAS_MOBILE
    sdk_poll();
#endif
    poll_shelf_samples();
    if (!gesture && !scene().captured() && !shortcuts_open && !configuration)
        poll_brushes();
    using namespace std::chrono;
    if (exporting.valid() && exporting.wait_for(seconds(0)) == std::future_status::ready) {
        try {
            exporting.get();
            message(tr("export.done"));
        } catch (const std::exception& e) {
            message(tr(e.what()));
        }
        rebuild = true;
    }
    if (!gesture && !dragging && !helper_drag && !scene().captured() && !motion)
        finish_references();
    if (!gesture && !helper_drag && !dragging && !scene().captured()) {
        poll_versions(*this);
        for (auto& [_, s] : parked)
            poll_versions(s);
    }
    poll_masks(*this);
    for (auto& [_, s] : parked)
        poll_masks(s);
    if (!gesture && !helper_drag) {
        poll_group();
        service_parked();
        poll_checkpoint();
        poll_file_views();
        poll_cel_imports();
        poll_cut_preset();
        finish_work();
        finish_saves();
        finish_new_drawings();
        finish_publish();
    }
    if (opening.valid() && !home.reading.valid() && opening.wait_for(seconds(0)) == std::future_status::ready) {
        const auto creating = std::exchange(cut.creating, CutPage::None);
        const bool browser = std::exchange(return_to_browser, false);
        const auto target = std::exchange(opening_target, CanvasTarget::Current);
        const auto owner = std::exchange(opening_owner, 0);
        const auto recent = std::exchange(home.relinking, {});
        try {
            auto incoming = opening.get();
            const auto& file = incoming.source_path().empty() ? incoming.import_origin() : incoming.source_path();
            if (!recent.empty() && !file.empty() && recent != file) {
                auto old = std::ranges::find(home.recent, recent, &RecentProject::path);
                if (old != home.recent.end())
                    home.relocate(*old, file);
            }
            const auto simplified = incoming.simplified_picture();
            const auto tracks =
                creating == CutPage::Create && incoming.sheet() ? incoming.sheet()->data().general.layer_count : 0;
            if (auto state = std::exchange(autosave.restoring, {})) {
                load(std::move(incoming));
                restore_view(std::move(*state));
            } else if (owner && !incoming.sheet()) {
                auto* host = session(owner);
                if (!host)
                    throw std::runtime_error("files.changed");
                const auto id = host->project.attach_root_picture(std::move(incoming));
                home.visible = false;
                prepare_canvas(target);
                focus_project(owner);
                file_view.from_sheet = false;
                file_view.open = xview.open = false;
                closed_tabs.erase(id);
                activate(id);
                remember_document();
            } else {
                // Create the destination only after a successful decode.
                const bool first = !project_serial;
                if (!first) {
                    home.visible = false;
                    prepare_canvas(target);
                }
                open_project(std::move(incoming));
                if (first && target == CanvasTarget::Floating)
                    new_document();
            }
            if (tracks) {
                try {
                    CutWindow::remember_tracks(opts.settings, tracks);
                } catch (const std::exception& e) {
                    message(tr(e.what()));
                }
            }
            if (simplified)
                message(tr("picture.effects"));
        } catch (const std::exception& e) {
            if (creating != CutPage::None) {
                cut.page = creating;
                cut.error = tr(e.what());
                message(tr("cut.failed") + cut.error);
                rebuild = true;
            } else if (autosave.restoring) {
                autosave.restoring.reset();
                if (!project_serial)
                    show_home();
                autosave.suspended = true;
                message(tr("session.unreadable") + tr(e.what()));
            } else if (!opts.capture.empty())
                throw;
            else {
                if (!project_serial)
                    show_home();
                if (browser && home.visible) {
                    show_files();
                    file_view.status = tr(e.what());
                }
                message(tr(e.what()));
                rebuild = true;
            }
        }
    }
    if (slider_preview || slider_job.valid())
        poll_slider();
    if (tone_preview || tone_job.valid())
        poll_tone();
    if (pick_state || pick_job.valid())
        poll_pick();
    if (hover_picker)
        hover_tick(Clock::now());
    poll_line_highlight();
    update_ants(Clock::now());
    if (!gesture && !playing && !motion && !opening.valid() && !xview.open) {
        strokes.prime(project, options.live_antialias);
        if (!options.live_antialias)
            strokes.warm_fill(project, keys.target(options.tool), options.process);
    }
    if (brush_editor)
        poll_brush_preview();
    poll_input_settings();
    poll_tablets();
    if (calibration)
        poll_pressure();
    poll_shadows(*this);
    for (auto& [_, other] : parked)
        poll_shadows(other);
    preview_gesture();
    drain_input();
    update_previews();
    update_liquid();
    scroll_playhead(Clock::now());
    motion_tick();
    advance_playback_icons(Clock::now());
    update_bar_controls(Clock::now());
    with_panel_document([&] {
        poll_sheet_images();
        poll_gallery();
        poll_picture_browser();
        poll_layer_tiles();
        poll_layer_region();
        if (sweep_layer_checks && !sweep_layer_checks(Clock::now()))
            sweep_layer_checks = {};
    });
    update_deck();
    poll_replace();
    poll_batch();
    poll_movies();
    poll_recording();
    observe_edits();
    poll_finish();
    poll_print();
    poll_media();
    media_tick();
    if (rebuild && !gesture && !dragging && !helper_drag && !scene().captured() && !scene().popup()) {
        rebuild = false;
        layout();
#ifndef RETAS_MOBILE
        // Shortcut exit can be synchronous, but its modal survives until layout.
        if (auto action = std::exchange(sdk_action_after_layout, {}))
            action();
#endif
    }
    if (!motion && !gesture && !dragging && !helper_drag && !opening.valid() && !scene().captured() && !rebuild &&
        project.sheet() && (scene().contains(Canvas) || xview.open) &&
        (project_to_canvas() || (!opts.cache_bytes && opts.capture.empty() && !background_paused &&
                                 preferences_.exposure_cache))) {
        try {
            prefetch_motion(false);
            update_canvas_exposure();
        } catch (const std::exception& e) {
            exposure_error = tr(e.what());
        }
    }
    update_tasks();
    sync_cursor();
    if (opts.check_playback && !diagnostic_complete)
        check_playback();
    if (opts.startup_check && project_serial && !diagnostic_complete && !opening.valid()) {
        if (!exposure_error.empty())
            throw std::runtime_error("Background exposure failed");
        for (const auto& [_, item] : cache)
            if (!item.error.empty())
                throw std::runtime_error("Render preview failed");
        if (diagnostic_image && !warming.valid() && !background_job.valid() && requested.empty() && !rebuild &&
            (!preferences_.exposure_cache || warmed || !project.sheet())) {
            if (diagnostic_frames >= 3) {
                diagnostic_complete = true;
                diagnostics::note("workspace.check.passed");
                window->close();
            } else
                scene().invalidate();
        }
    }
    if (!opts.capture.empty() && !capture_queued && !opening.valid() && !background_job.valid() && requested.empty() &&
        media_ready() && prepared.size() == project.drawings().size()) {
        for (auto& [_, item] : cache)
            if (!item.error.empty())
                throw std::runtime_error(item.error);
        capture_queued = true;
        window->request_capture([this](auto image) {
            capture(image, opts.capture);
            window->close();
        });
    }
}
void App::queue_save(DrawingId id, fs::path path) {
    enqueue_save(id, std::move(path), preferences_.saved_minimum_width);
    message(last_notice);
}
bool App::save_after_contact(std::string_view command) {
    if (command != "FILE_SAVE" && command != "STUDIO_SAVE_ALL")
        return false;
    if (free_transform && free_transform->committing) {
        using Save = TransformSession::Save;
        auto& save = free_transform->save_after;
        if (command == "STUDIO_SAVE_ALL")
            save = Save::All;
        else if (save == Save::None)
            save = Save::Drawing;
        message(tr("save.afterTransform"), false);
        return true;
    }
    // Line endpoints and lasso vertices have no stamp job until release.
    // Attach the save to the pending path, not the pre-edit revision.
    if (!gesture) {
        if (!helper_drag && !point_path)
            return false;
        switch (effective_tool) {
        case Tool::Line:
        case Tool::Curve:
        case Tool::Shape:
        case Tool::Polyline:
        case Tool::Figure:
        case Tool::Comic:
        case Tool::Effects:
        case Tool::Gradient:
        case Tool::FillRegion:
        case Tool::Redraw:
            break;
        default:
            if (!shape_input(effective_tool))
                return false;
        }
    }
    if (command == "STUDIO_SAVE_ALL" || contact_save == ContactSave::All)
        contact_save = ContactSave::All;
    else
        contact_save = ContactSave::Drawing;
    message(tr("save.afterLift"), false);
    return true;
}
void App::save_all() {
    if (save_after_contact("STUDIO_SAVE_ALL"))
        return;
    if (dialog || opening.valid() || gesture || helper_drag)
        return;
    if (cut.job.valid() || xview.adding.valid() || writing()) {
        cut.save_again = true;
        message(tr("app.the_latest_revision_will_be_saved_next"));
        return;
    }
    if (project.spider_file()) {
        try {
            if (project.source_path().empty())
                cut_page(CutPage::SpiderSave);
            else
                save_spider(project.source_path());
        } catch (const std::exception& e) {
            fail_saves(e, project.source_path());
            rebuild = true;
        }
        return;
    }
    if (const auto target = project.picture_target(); !target.empty()) {
        try {
            if (target == project.import_origin()) {
                cut.job = project.publish_psd();
                cut.work_save = cut.saving_original = true;
                cut.clip_job = false;
                rebuild = true;
                message(tr("cut.writing"));
            } else if (fs::exists(target)) {
                cut_page(CutPage::SpiderSave);
                cut.error = tr("spider.exists");
            } else
                save_spider(target);
        } catch (const std::exception& e) {
            fail_saves(e, target);
            rebuild = true;
        }
        return;
    }
    if (project.clip_file()) {
        if (project.source_path().empty()) {
            cut_page(CutPage::ClipSave);
            return;
        }
        try {
            save_clip(project.source_path(), true);
        } catch (const std::exception& e) {
            fail_saves(e, project.source_path());
            rebuild = true;
        }
        return;
    }
    if (!project.sheet() && project.editable() && project.active().document->path.empty()) {
        save(true);
        return;
    }
    if (project.sheet() && project.root().empty() && project.sheet_path().empty()) {
        cut_page(CutPage::Save);
        return;
    }
    if (project.packed() || project.edited_pictures() || project.first_sheet_pending() ||
        ((project.pending_relocations() || project.timeline_count() > 1 || project.changed_timeline_settings()) &&
         !project.sheet_path().empty())) {
        if (project.requires_package_copy()) {
            fail_saves(std::runtime_error("star.changed"), project.source_path());
            rebuild = true;
            return;
        }
        cut.work_save = true;
        cut.job =
            project.publish_cut(project.source_path(), bank, true, preferences_.saved_minimum_width, stored_profile());
        message(tr("cut.writing"));
        rebuild = true;
        return;
    }
    if (project.working_cut()) {
        start_batch({});
        return;
    }
    const bool unplaced = std::ranges::any_of(
        project.drawings(), [](const Drawing& item) { return !item.reference_only && item.document->path.empty(); });
    if (!unplaced && (!project.sheet() || !project.sheet_path().empty() || !project.sheet()->modified())) {
        start_batch({});
        return;
    }
    dialog = true;
    message(tr("app.choose_a_folder_for_the_new_drawings_and"));
    window->open_folder([this](std::string path) {
        dialog = false;
        if (path.empty())
            return;
        try {
            start_batch(path_of(path));
        } catch (const std::exception& e) {
            message(tr(e.what()));
        }
    });
}
void App::start_batch(const fs::path& path) {
    prepare_batch(path, preferences_.saved_minimum_width);
    message(last_notice);
    rebuild = true;
}
void App::finish_saves() {
    if (saving.empty())
        return;
    auto before = saving.size();
    auto changed = poll_saved(preferences_.saved_minimum_width);
    if (changed.empty() && before == saving.size())
        return;
    message(last_notice);
    if (!changed.empty()) {
        // A save can change the title and session paths, never the pixels.
        autosave.captured = {};
        saved_group.clear();
        update_caption();
        remember_recent(true);
    }
    rebuild = true;
}
void App::export_png() { export_action("png"); }
void App::save(bool save_as) {
    if (save_as && free_transform && free_transform->committing) {
        free_transform->save_after = TransformSession::Save::As;
        message(tr("save.afterTransform"), false);
        return;
    }
    if (!save_as && save_after_contact("FILE_SAVE"))
        return;
    if (masks.busy()) {
        if (!save_as)
            cut.save_again = true;
        message(tr(save_as ? "matte.busy" : "app.the_latest_revision_will_be_saved_next"));
        return;
    }
#ifndef RETAS_MOBILE
    if (!save_as && !gesture && !helper_drag && !dialog && !opening.valid() && project.editable())
        sdk_checkpoint();
#endif
    if (!save_as &&
        (project.packed() || project.clip_file() || project.spider_file() || !project.picture_target().empty() ||
         project.edited_pictures() || (project.editable() && project.active().picture) ||
         project.first_sheet_pending() || (project.sheet() && project.folder_project() && !project.editable()) ||
         project.timeline_count() > 1 || project.changed_timeline_settings() || project.pending_relocations() ||
         project.media().modified() || (project.light_modified() && !project.metadata().path().empty()))) {
        save_all();
        return;
    }
    if (!save_as && project.sheet() && project.sheet_path().empty() && project.root().empty()) {
        save_all();
        return;
    }
    if (!save_as && project.working_cut() && project.active_id() && project.active().document->path.empty()) {
        save_all();
        return;
    }
    if (cut.job.valid() || group_saving || autosave.job.valid() || autosave.score.valid()) {
        if (!save_as)
            cut.save_again = true;
        message(tr("cut.writing"));
        return;
    }
    if (!project.editable() || gesture || opening.valid())
        return;
    auto& d = project.active();
    auto id = d.id;
    if (auto it = saving.find(id); it != saving.end()) {
        if (save_as) {
            message(tr("app.wait_for_background_saves_to_finish"));
            return;
        }
        it->second.pending = true;
        message(tr("app.queued_the_latest_revision_for_saving"));
        return;
    }
    if (!save_as && !d.document->path.empty()) {
        queue_save(id, d.document->path);
        return;
    }
    dialog = true;
    window->save_file(d.name, [this, id](std::string file) {
        dialog = false;
        if (file.empty())
            return;
        try {
            if (ascii_lower(utf8(path_of(file).extension())) == ".spider")
                save_spider(path_of(file), true);
            else if (ascii_lower(utf8(path_of(file).extension())) == ".clip")
                save_clip(path_of(file), true, true);
            else
                queue_save(id, path_of(file));
        } catch (const std::exception& e) {
            message(tr(e.what()));
        }
    });
}
}  // namespace retas::studio
