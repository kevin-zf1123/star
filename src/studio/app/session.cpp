#include "app.hpp"
#include <algorithm>

namespace retas::studio {
using namespace std::chrono_literals;
fs::path App::session_path() const {
    if (opts.settings.empty() || !opts.capture.empty() || opts.demo)
        return {};
    auto path = opts.settings;
    return path.replace_extension(".session.msgpack");
}
void App::add_windows(SessionView& view, std::uint64_t serial) const {
    if (documents.size() < 2)
        return;
    for (auto& [slot, stored] : documents) {
        auto pos = slot == active_view ? live_position() : stored;
        if (pos.serial != serial)
            continue;
        view.windows.push_back({slot, pos.drawing, pos.bank, pos.track, pos.frame, pos.first_track, pos.first_frame,
                                pos.zoom, pos.angle, pos.pan.x, pos.pan.y, pos.sheet, pos.unbound, pos.hidden,
                                pos.flip_x, pos.flip_y, slot == active_view});
    }
}
std::map<std::uint64_t, App::SessionVersion> App::group_version() const {
    std::map<std::uint64_t, SessionVersion> versions;
    versions.emplace(project_serial, version());
    for (const auto& [serial, state] : parked) {
        auto& v = versions[serial];
        v.serial = serial;
        v.active = state.project.active_id();
        v.sheet = state.project.sheet() ? state.project.sheet()->state_generation() : 0;
        v.timelines = state.project.timeline_revision();
        v.mapping = state.project.mapping_revision();
        v.media = state.project.media().revision();
        v.light = state.project.light_version();
        v.view = state.session_view();
        add_windows(v.view, serial);
        for (auto& d : state.project.drawings())
            if (!d.reference_only)
                v.drawings.push_back(state.project.key(d.id));
    }
    return versions;
}
bool App::checkpoint_group(bool force, bool quit, bool discard) {
    if (group_job.valid()) {
        group_again |= force;
        group_quit |= quit;
        group_discard = discard;
        return true;
    }
    if (busy() || has_background_writes() || opening.valid() || gesture || helper_drag || dialog || dragging)
        return false;
    if (!force && (scene().captured() || scene().modal() || playing || motion))
        return false;
    autosave.due = Clock::now() + std::chrono::seconds(preferences_.every_step ? 60 : preferences_.autosave_seconds);
    auto versions = group_version();
    if (!force && saved_active == project_serial && versions == saved_group)
        return false;
    std::vector<SessionMember> members;
    members.push_back({recovery_key, &project, versions.at(project_serial).view});
    for (auto& [serial, s] : parked)
        members.push_back({s.recovery_key, &s.project, versions.at(serial).view});
    const bool local = recovery_pending() && !quit && !discard;
    try {
        group_job =
            SessionArchive::save_group(std::move(members), session_path(),
                                       !local && preferences_.write_back && !discard && preferences_.auto_enabled(),
                                       preferences_.saved_minimum_width, discard);
        group_saving = true;
        if (recovery == Recovery::Pending)
            recovery = Recovery::Writing;
        for (auto& [_, s] : parked) {
            s.group_saving = true;
            if (s.recovery == Recovery::Pending)
                s.recovery = Recovery::Writing;
        }
        saved_group = std::move(versions);
        saved_active = project_serial;
        group_quit = quit;
        group_discard = discard;
        group_again = false;
    } catch (const std::exception& e) {
        if (local) {
            if (recovery == Recovery::Pending)
                recovery = Recovery::Failed;
            for (auto& [_, s] : parked)
                if (s.recovery == Recovery::Pending)
                    s.recovery = Recovery::Failed;
            rebuild = true;
        }
        message(tr("session.failed") + tr(e.what()));
    }
    return true;
}
void App::poll_group() {
    if (!group_job.valid() || group_job.wait_for(0ms) != std::future_status::ready)
        return;
    group_saving = false;
    for (auto& [_, s] : parked)
        s.group_saving = false;
    const auto quit = std::exchange(group_quit, false), again = std::exchange(group_again, false);
    try {
        auto result = group_job.get();
        bool clean = true;
        auto current = group_version();
        for (auto& [key, part] : result.members) {
            ProjectSession* owner = nullptr;
            if (recovery_key == key)
                owner = this;
            else
                for (auto& [_, s] : parked)
                    if (s.recovery_key == key) {
                        owner = &s;
                        break;
                    }
            if (!owner) {
                clean = false;
                continue;
            }
            if (!SessionArchive::finish(owner->project, part))
                clean = false;
            saved_checkpoint(*owner, part);
            owner->checkpoint_notice(part);
            if (!result.published && owner->recovery == Recovery::Local)
                owner->recovery = Recovery::Failed;
        }
        if (!result.error.empty() || !result.published) {
            saved_group.clear();
            message(tr(result.published ? "session.local_fallback" : "session.failed") +
                    (save_error.empty() ? tr(result.error) : save_error));
            rebuild = true;
            return;
        }
        if (again || !clean || (quit && (current != saved_group || saved_active != project_serial))) {
            checkpoint(true, quit, group_discard);
            return;
        }
        if (quit) {
            remember_layout();
            window->close();
            return;
        }
        update_caption();
        message(!save_error.empty() ? recovery_notice() : tr("session.saved"), false);
        rebuild = true;
    } catch (const std::exception& e) {
        if (recovery == Recovery::Writing)
            recovery = Recovery::Failed;
        for (auto& [_, s] : parked)
            if (s.recovery == Recovery::Writing)
                s.recovery = Recovery::Failed;
        rebuild = true;
        saved_group.clear();
        message(tr("session.failed") + tr(e.what()));
    }
}
void App::restore_projects(RestoredSession& restored) {
    if (!restored.key.empty())
        recovery_key = restored.key;
    else if (!restored.view.local_recording.empty() && project.source_path().empty())
        recovery_key = restored.view.local_recording;
    if (project.source_path().empty())
        attach_recording(*this);
    if (restored.partial)
        message(tr("views.missing"));
    documents.clear();
    active_view = 0;
    auto positions = [&](const RestoredSession& loaded, std::uint64_t serial) {
        for (auto& v : loaded.view.windows) {
            auto id = ui::Id(v.id);
            if (v.id != id ||
                (id && (!panels.layout.panels.contains(id) || panels.layout.panels.at(id).kind != Panel::Document ||
                        (!panels.layout.dock.stack(id) && !panels.layout.in_main(id)))))
                continue;
            auto& d = documents[id];
            d.serial = serial;
            d.drawing = v.drawing;
            d.bank = v.bank;
            d.track = v.track;
            d.frame = v.frame;
            d.first_track = v.left;
            d.first_frame = v.top;
            d.sheet = v.sheet;
            d.hidden = v.hidden;
            d.unbound = v.unbound;
            d.flip_x = v.flip_x;
            d.flip_y = v.flip_y;
            d.angle = v.angle;
            d.zoom = v.zoom;
            d.pan = {v.x, v.y};
            d.anchor = {v.bank, v.track, v.frame};
            if (v.active && serial == project_serial)
                active_view = id;
        }
    };
    positions(restored, project_serial);
    for (auto& other : restored.others) {
        auto& s = parked[++next_serial];
        s.project_serial = next_serial;
        s.project = std::move(other.project);
        restore_local_media(s.project);
        s.masks.inspect(s.project);
        s.project.set_light_defaults(preferences_.table.through_on_flip, preferences_.onion_steps);
        s.project.set_paper_alignment(preferences_.paper_alignment);
        s.project.set_original_opacity(preferences_.table.original_opacity());
        s.profile = std::move(other.profile);
        s.recovery_key = other.key;
        attach_recording(s);
        s.autosave.due = autosave.due;
        auto& p = s.project;
        s.playback = other.view.playback;
        auto& v = other.view;
        s.bank = v.bank;
        s.closed_tabs = std::move(v.closed);
        s.unbound = v.unbound;
        s.zoom = v.zoom;
        s.angle = v.angle;
        s.pan = {v.x, v.y};
        s.flip_x = v.flip_x;
        s.flip_y = v.flip_y;
        if (auto* sheet = p.sheet()) {
            auto& g = sheet->data().general;
            s.range_end = std::size_t(p.frame_count() - 1);
            s.track = std::min(v.track, std::size_t(g.layer_count - 1));
            s.frame = std::min(v.frame, s.range_end);
            p.seek(s.bank, s.track, s.frame);
            s.xview.open = v.sheet;
            s.xview.cursor = s.xview.anchor = {s.bank, s.track, s.frame};
        }
        if (other.active && !v.sheet && (v.unbound || !p.sheet()))
            p.activate(other.active);
        if (v.hidden)
            p.hide_drawing();
        frames->register_project(p);
        positions(other, s.project_serial);
    }
    if (auto it = documents.find(active_view); it != documents.end() && it->second.serial == project_serial)
        apply_document(it->second);
    remember_document();
    if (!documents.contains(0))
        documents.emplace(0, live_position());
    rebuild = true;
}
void App::restore_session() {
    auto path = session_path();
    if (opening.valid() || writing() || project.modified() || project.light_modified() || !parked.empty() ||
        path.empty())
        return;
    auto result = std::make_shared<RestoredSession>();
    autosave.restoring = result;
    opening = std::async(std::launch::async, [path, options = opts.open, result] {
        *result = SessionArchive::read(path, options);
        return std::move(result->project);
    });
    message(tr("session.opening"), false);
}
void App::restore_view(RestoredSession restored) {
    auto& v = restored.view;
    playback = v.playback;
    bank = v.bank;
    if (auto s = project.sheet()) {
        const auto& g = s->data().general;
        track = std::min(v.track, std::size_t(g.layer_count - 1));
        frame = std::min(v.frame, std::size_t(g.frame_count - 1));
        project.seek_display(bank, track, frame);
    }
    closed_tabs = std::move(v.closed);
    if (restored.active && (!v.sheet && (v.unbound || !project.sheet() || !v.hidden))) {
        project.activate(restored.active);
        unbound = v.unbound || !project.sheet() || restored.active != project.displayed(bank, track, frame);
    }
    if (v.hidden)
        project.hide_drawing();
    if (v.sheet && project.sheet() && !xview.open)
        toggle_sheet();
    modal_mapping = false;
    film_assignment.reset();
    candidate.reset();
    profile = std::move(restored.profile);
    display_changed();
    resolve_tool();
    const auto* requested = keys.slot(v.subtool);
    if (!brush_book.ready && (v.tool == tool_code(Tool::Ink) ||
                              (requested && requested->owns_tip() && v.tool == tool_code(requested->tool))))
        brush_book.restore = v.subtool;
    if (auto tool = native_tool(v.tool); tool && tool_choice(*tool)) {
        auto slot = keys.slot(v.subtool);
        choose_tool(*tool, slot && slot->tool == *tool ? v.subtool : std::string{});
    }
    zoom = v.zoom;
    pan = {v.x, v.y};
    angle = v.angle;
    flip_x = v.flip_x;
    flip_y = v.flip_y;
    refresh();
    message(tr(restored.external_change ? "session.changed"
               : restored.recovered     ? "session.recovered"
                                        : "session.opened"));
    restore_projects(restored);
}
App::SessionVersion App::version() const {
    SessionVersion rev;
    rev.serial = project_serial;
    rev.timelines = project.timeline_revision();
    rev.active = project.active_id();
    rev.mapping = project.mapping_revision();
    rev.media = project.media().revision();
    rev.light = project.light_version();
    if (auto score = project.sheet())
        rev.sheet = score->state_generation();
    for (auto& d : project.drawings())
        if (!d.reference_only)
            rev.drawings.push_back({d.id, d.document->state_generation()});
    rev.view = session_view();
    auto& v = rev.view;
    v.tool = tool_code(options.tool);
    v.subtool = keys.current(options.tool);
    add_windows(v, project_serial);
    return rev;
}
bool App::observe_autosave_edits() {
    // The normal idle path compares only the active revision, sheet and
    // inexpensive project counters. A background batch or an explicit
    // refresh also checks inactive drawings. Panning and opening a menu
    // must not generate a save to a local-only recovery session.
    auto changed = [this](ProjectSession& s, const SessionVersion* baseline) {
        const auto& p = s.project;
        AutoSave::ObservedEdit current{};
        if (p.active_id())
            current.drawing = p.key(p.active_id());
        if (auto* sheet = p.sheet())
            current.sheet = sheet->state_generation();
        current.mapping = p.mapping_revision();
        current.media = p.media().revision();
        current.light = p.light_revision();
        current.timing = p.timing_revision();
        auto& state = s.autosave;
        if (!state.check_edit && state.observed == current)
            return false;
        state.observed = current;
        state.check_edit = false;
        if (!p.modified() && !p.light_modified())
            return false;
        if (!baseline || baseline->serial != s.project_serial || current.sheet != baseline->sheet ||
            current.media != baseline->media || current.mapping != baseline->mapping ||
            p.light_version() != baseline->light || p.timeline_revision() != baseline->timelines)
            return true;
        std::size_t n = 0;
        for (auto& art : p.drawings())
            if (!art.reference_only) {
                if (n >= baseline->drawings.size() || baseline->drawings[n++] != p.key(art.id))
                    return true;
            }
        return n != baseline->drawings.size();
    };
    if (parked.empty())
        return changed(*this, &autosave.captured);
    auto group = [&](ProjectSession& s) {
        auto i = saved_group.find(s.project_serial);
        return changed(s, i == saved_group.end() ? nullptr : &i->second);
    };
    bool update = group(*this);
    for (auto& [_, s] : parked)
        if (group(s))
            update = true;
    return update;
}
bool App::checkpoint(bool force, bool quit, bool discard) {
    auto& a = autosave;
    auto path = session_path();
    const bool local = recovery_pending() && !quit && !discard;
    if (path.empty() || !project_serial || a.suspended || settings_error) {
        if (local) {
            if (recovery == Recovery::Pending)
                recovery = Recovery::Failed;
            for (auto& [_, s] : parked)
                if (s.recovery == Recovery::Pending)
                    s.recovery = Recovery::Failed;
            rebuild = true;
        }
        return false;
    }
    if (local)
        force = true;
    auto now = Clock::now();
    if (!force && (!preferences_.auto_enabled() || now < a.due)) {
        if (!preferences_.every_step || busy() || has_background_writes() || group_job.valid() || gesture ||
            helper_drag || dragging || dialog || scene().captured() || scene().modal() || playing || motion ||
            opening.valid() || !observe_autosave_edits())
            return false;
    }
    if (!parked.empty() || group_job.valid())
        return checkpoint_group(force, quit, discard);
    if (masks.busy() || shadows.busy() || !shadows.saves.empty() || opening.valid() || a.media.valid() ||
        work_job.valid() || cut.job.valid() || xview.adding.valid() || dialog || gesture || helper_drag || dragging ||
        !saving.empty() || a.score.valid())
        return false;
    if (a.job.valid()) {
        a.quit |= quit;
        a.again |= force;
        a.discard = discard;
        return true;
    }
    if (!force && (scene().captured() || scene().modal() || playing || motion))
        return false;
    a.due = now + std::chrono::seconds(preferences_.every_step ? 60 : preferences_.autosave_seconds);
    auto current = version();
    if (!force && current == a.captured)
        return false;
    a.captured = std::move(current);
    a.quit = quit;
    a.discard = discard;
    try {
        a.job = SessionArchive::save(project, a.captured.view, path,
                                     !local && preferences_.write_back && !discard && preferences_.auto_enabled(),
                                     preferences_.saved_minimum_width, discard);
        if (recovery == Recovery::Pending)
            recovery = Recovery::Writing;
    } catch (const std::exception& e) {
        if (recovery == Recovery::Pending) {
            recovery = Recovery::Failed;
            rebuild = true;
        }
        a.captured = {};
        a.quit = false;
        message(tr("session.failed") + tr(e.what()));
    }
    return true;
}
void App::queue_sheet(const fs::path& path, bool batch) {
    if ((project.pending_relocations() || project.timeline_count() > 1) && path == project.sheet_path()) {
        save_all();
        return;
    }
    if (writing())
        throw std::logic_error(tr("app.wait_for_background_saves_to_finish"));
    autosave.manual_sheet = !batch;
    autosave.score = project.save_sheet_async(path);
    message(tr("cut.writing"));
}
void App::poll_checkpoint() {
    auto& a = autosave;
    if (a.score.valid() && a.score.wait_for(0ms) == std::future_status::ready) {
        poll_sheet(preferences_.saved_minimum_width);
        message(last_notice);
        rebuild = true;
    }
    if (a.job.valid() && a.job.wait_for(0ms) == std::future_status::ready) {
        try {
            auto result = a.job.get();
            auto live = version();
            const bool changed = live.drawings != a.captured.drawings || live.sheet != a.captured.sheet ||
                                 live.mapping != a.captured.mapping || live.media != a.captured.media ||
                                 live.light != a.captured.light || (a.quit && live != a.captured);
            const bool same = a.captured.serial == project_serial;
            const bool clean = same && SessionArchive::finish(project, result);
            if (same) {
                auto previous = recovery;
                saved_checkpoint(*this, result);
                checkpoint_notice(result);
                if (previous != recovery || !result.error.empty())
                    rebuild = true;
            }
            if (!same) {
                a.quit = a.again = false;
                return;
            }
            if (!result.drawings.empty() || result.sheet || result.package) {
                update_caption();
                rebuild = true;
            }
            if (!result.error.empty() || !result.published) {
                a.quit = a.again = false;
                a.captured = {};
                message(tr(result.published ? "session.local_fallback" : "session.failed") + save_error);
                return;
            }
            if (a.again || !clean || changed) {
                a.again = false;
                checkpoint(true, a.quit, a.discard);
                return;
            }
            a.captured = version();
            if (a.quit) {
                remember_layout();
                window->close();
                return;
            }
            if (!result.drawings.empty() || result.sheet || result.package || result.recovered)
                message(tr(result.recovered ? "session.local_saved" : "session.saved"), false);
        } catch (const std::exception& e) {
            a.captured = {};
            a.quit = a.again = false;
            save_error = tr(e.what());
            save_target = write_destination();
            save_warning = SaveWarning::Options;
            recovery = Recovery::Failed;
            rebuild = true;
            message(tr("session.failed") + save_error);
        }
    }
    if (!a.job.valid())
        checkpoint();
}
}  // namespace retas::studio
