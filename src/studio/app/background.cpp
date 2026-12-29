#include "app.hpp"
#include <algorithm>

namespace retas::studio {

namespace {
std::string write_problem(const std::error_code& code, std::string_view reason) {
    if (!code)
        return tr(reason);
    const char* message = "save.io";
    if (code == std::errc::permission_denied || code == std::errc::operation_not_permitted ||
        code == std::errc::read_only_file_system)
        message = "save.access";
    if (code == std::errc::no_space_on_device)
        message = "save.space";
    if (code == std::errc::device_or_resource_busy || code == std::errc::text_file_busy)
        message = "save.locked";
    if (code == std::errc::filename_too_long)
        message = "save.longPath";
#ifdef _WIN32
    if (code.category() == std::system_category()) {
        // Win32 codes can map to the same portable errc. Preserve the
        // difference between an open handle and a denied replacement.
        switch (code.value()) {
        case 5:
        case 19:
        case 1314:
            message = "save.access";
            break;
        case 32:
        case 33:
        case 1224:
            message = "save.locked";
            break;
        case 39:
        case 112:
            message = "save.space";
            break;
        case 206:
            message = "save.longPath";
            break;
        }
        return tr(message) + " (Win32 " + std::to_string(code.value()) + ")";
    }
#endif
    return tr(message) + " (" + std::to_string(code.value()) + ")";
}
}  // namespace
fs::path ProjectSession::write_destination() const {
    if (project.packed() || project.clip_file() || project.spider_file())
        return project.source_path();
    if (project.working_cut() && !project.root().empty())
        return project.root();
    if (project.active_id() && !project.active().document->path.empty())
        return project.active().document->path;
    return project.source_path();
}
void ProjectSession::clear_write_error() {
    save_target.clear();
    save_warning = SaveWarning::Closed;
    save_error.clear();
    recovery = Recovery::None;
}
std::string ProjectSession::recovery_notice() const {
    switch (recovery) {
    case Recovery::Pending:
    case Recovery::Writing:
        return tr("save.recovering");
    case Recovery::Local:
        return tr("save.localOnly");
    case Recovery::Failed:
        return tr("save.noRecovery");
    case Recovery::None:
        break;
    }
    return tr("save.notWritten");
}
void ProjectSession::checkpoint_notice(const Checkpoint& result) {
    if (!result.error.empty()) {
        save_warning = SaveWarning::Options;
        save_target = (project.packed() || project.clip_file() || project.spider_file()) ? project.source_path()
                                                                                         : result.failed_path;
        if (save_target.empty())
            save_target = write_destination();
        save_error = write_problem(result.failed_code, result.error);
        recovery = result.published && result.recovered ? Recovery::Local : Recovery::Failed;
    } else if (recovery == Recovery::Writing && project.modified()) {
        recovery = result.published && result.recovered ? Recovery::Local : Recovery::Failed;
    } else if (!project.modified() && !project.light_modified())
        clear_write_error();
}
bool App::recovery_pending() const {
    return recovery == Recovery::Pending ||
           std::ranges::any_of(parked, [](auto& row) { return row.second.recovery == Recovery::Pending; });
}
void ProjectSession::enqueue_save(DrawingId id, fs::path path, std::optional<bool> minimum) {
    if (shadows.contains(id)) {
        auto [it, inserted] = shadows.saves.emplace(id, path);
        if (!inserted && it->second != path)
            throw std::logic_error(tr("app.wait_for_this_save_to_finish_before_using"));
        last_notice = tr("shadow.save_after");
        return;
    }
    if (auto it = saving.find(id); it != saving.end()) {
        if (it->second.path != path)
            throw std::logic_error(tr("app.wait_for_this_save_to_finish_before_using"));
        it->second.pending = true;
        last_notice = (tr("app.the_latest_revision_will_be_saved_next"));
        return;
    }
    for (const auto& [_, s] : saving)
        if (s.path == path)
            throw std::logic_error(tr("app.another_drawing_is_being_saved_to_this_path"));
    auto job = project.save_async(id, path, minimum);
    saving.emplace(id, Saving{std::move(job), std::move(path)});
    last_notice = (tr("app.saving") + project.drawing(id).name);
}
void ProjectSession::prepare_batch(const fs::path& folder, std::optional<bool> minimum) {
    if (writing())
        throw std::logic_error(tr("app.wait_for_the_current_save_to_finish"));
    decltype(save_batch) next;
    std::set<fs::path> names;
    for (auto& item : project.drawings()) {
        const auto& doc = *item.document;
        if (item.reference_only || (!doc.modified() && !doc.path.empty()))
            continue;
        auto path = project.drawing_destination(item.id);
        if (path.empty()) {
            if (folder.empty())
                throw std::invalid_argument(tr("app.choose_an_output_folder"));
            path = folder / path_of(item.name).filename();
            if (fs::exists(path))
                throw std::runtime_error(tr("app.drawing_name_already_in_use_choose_an_empty"));
        }
        if (!names.insert(path).second)
            throw std::runtime_error(tr("app.several_drawings_have_the_same_filename"));
        next.emplace_back(item.id, std::move(path));
    }
    fs::path score;
    if (auto* sheet = project.sheet();
        sheet && (sheet->modified() || (!folder.empty() && project.sheet_path().empty()))) {
        score = project.sheet_path();
        if (!score.empty() && score.extension() != ".sxf" && score.extension() != ".SXF") {
            score.replace_extension(".sxf");
            if (fs::exists(score))
                throw std::runtime_error(tr("cut.existing_sheet"));
        }
        if (score.empty()) {
            if (folder.empty())
                throw std::invalid_argument(tr("app.save_a_copy_of_the_timing_sheet_first"));
            score = folder / "cut.sxf";
            if (fs::exists(score))
                throw std::runtime_error(tr("app.this_folder_already_contains_cut_sxf_choose_an"));
        }
    }
    save_batch = std::move(next);
    batch_sheet = std::move(score);
    try {
        advance_batch(minimum);
    } catch (...) {
        save_batch.clear();
        batch_sheet.reset();
        throw;
    }
}
void ProjectSession::advance_batch(std::optional<bool> minimum) {
    if (writing())
        return;
    if (!save_batch.empty()) {
        auto [id, file] = std::move(save_batch.front());
        save_batch.pop_front();
        enqueue_save(id, std::move(file), minimum);
        return;
    }
    const auto score = std::exchange(batch_sheet, std::nullopt);
    project.save_registrations();
    if (score && !score->empty()) {
        autosave.manual_sheet = false;
        autosave.score = project.save_sheet_async(*score);
        last_notice = tr("cut.writing");
        return;
    }
    if (project.media().modified() && !project.packed() && !project.sheet_path().empty()) {
        autosave.media = std::async(
            std::launch::async, [media = project.media(), path = project.sheet_path()] { return media.save(path); });
        last_notice = tr("cut.writing");
        return;
    }
    project.save_mappings();
    if (!project.modified() && !project.light_modified())
        clear_write_error();
    last_notice = (project.modified() ? tr("app.saved_there_are_more_recent_changes")
                                      : tr("app.saved_all_drawings_and_the_timing_sheet"));
}
std::vector<DrawingId> ProjectSession::poll_saved(std::optional<bool> minimum) {
    std::vector<DrawingId> updated;
    using namespace std::chrono;
    for (auto it = saving.begin(); it != saving.end();) {
        if (it->second.job.wait_for(seconds(0)) != std::future_status::ready) {
            ++it;
            continue;
        }
        const bool batch = batch_sheet.has_value();
        const auto id = it->first;
        auto current = std::move(it->second);
        it = saving.erase(it);
        try {
            bool clean = project.finish_save(current.job.get());
            ++saved_drawings;
            if (clean && (current.path == save_target || !project.modified()))
                clear_write_error();
            if (!batch)
                project.save_registrations();
            if (current.pending && !clean)
                enqueue_save(id, std::move(current.path), minimum);
            else
                last_notice = ((clean ? tr("app.saved") : tr("app.saved_an_earlier_revision_new_edits_remain")) +
                               project.drawing(id).name);
            if (batch)
                advance_batch(minimum);
            updated.push_back(id);
        } catch (const std::exception& e) {
            fail_saves(e, current.path);
        }
    }
    return updated;
}
void ProjectSession::fail_saves(const std::exception& e, const fs::path& target) {
    save_batch.clear();
    batch_sheet.reset();
    cut.save_again = false;
    save_warning = SaveWarning::Options;
    save_target = target;
    if (auto fs_error = dynamic_cast<const fs::filesystem_error*>(&e); fs_error && !fs_error->path1().empty())
        save_target = fs_error->path1();
    if (save_target.empty() || project.packed() || project.clip_file() || project.spider_file())
        save_target = write_destination();
    const auto* system = dynamic_cast<const std::system_error*>(&e);
    save_error = write_problem(system ? system->code() : std::error_code{}, e.what());
    recovery = project.modified() ? Recovery::Pending : Recovery::None;
    last_notice = tr("save.notWritten") + "  " + utf8(save_target.filename()) + "  ·  " + save_error;
}
void ProjectSession::poll_media_save(std::optional<bool> minimum) {
    try {
        project.media().finish(autosave.media.get());
        advance_batch(minimum);
    } catch (const std::exception& e) {
        fail_saves(e);
    }
}
void ProjectSession::poll_sheet(std::optional<bool> minimum) {
    try {
        auto result = autosave.score.get();
        auto name = utf8(result.path);
        bool current = project.finish_sheet(std::move(result));
        if (current && (!project.modified() || project.sheet_path() == save_target))
            clear_write_error();
        if (autosave.manual_sheet)
            last_notice = tr(current ? "app.saved" : "app.saved_an_earlier_revision_new_edits_remain") + name;
        else
            advance_batch(minimum);
    } catch (const std::exception& e) {
        fail_saves(e);
    }
}
SessionView ProjectSession::session_view() const {
    SessionView v;
    v.bank = bank;
    v.track = track;
    v.frame = frame;
    v.zoom = zoom;
    v.angle = angle;
    v.x = pan.x;
    v.y = pan.y;
    v.flip_x = flip_x;
    v.flip_y = flip_y;
    v.sheet = xview.open;
    v.unbound = unbound;
    v.hidden = project.blank();
    v.playback = playback;
    v.closed = closed_tabs;
    if (project.source_path().empty())
        v.local_recording = recovery_key;
    return v;
}
bool App::has_background_writes() const {
    return std::ranges::any_of(parked, [](auto& item) { return item.second.busy(); });
}
bool App::receive_parked(Result& reply) {
    auto id = reply.key.drawing.id;
    for (auto& [serial, s] : parked) {
        auto it = s.requested.find(id);
        if (it == s.requested.end() || it->second != reply.key)
            continue;
        s.requested.erase(it);
        if (!s.project.current(reply.key.drawing))
            return true;
        auto& c = s.cache[id];
        c = {};
        c.key = reply.key.drawing;
        c.error = reply.error;
        if (c.error.empty()) {
            c.layer_paper = reply.background;
            auto& thumb = reply.thumbnail;
            if (!thumb.rgba.empty()) {
                c.set_thumbnail(thumb);
                c.thumb_used = ++last_use;
            }
            if (!reply.pixels.empty() &&
                ((s.recording && s.recording->pending(c.key)) ||
                 std::ranges::any_of(
                     browser_images.detail,
                     [&](const auto& pair) { return pair.second.serial == serial && pair.second.drawing == id; }) ||
                 std::ranges::any_of(documents, [&](auto& view) {
                     const auto& pos = view.second;
                     return pos.serial == serial && !pos.sheet && !pos.hidden && pos.drawing == id;
                 }))) {
                c.pixels = std::move(reply.pixels);
                c.picture = picture(c.pixels, reply.key.region.width, reply.key.region.height,
                                    paper_background(s.project, c.layer_paper));
            }
        }
        if (s.recording && (!reply.key.thumbnail || !reply.key.thumbnail->only))
            s.recording->complete(c.key, c.picture);
        s.prepared.insert(id);
        redraw(BrowserGrid);
        redraw(SubviewImage);
        trim_thumbnails();
        for (auto& [host, view] : passive_documents)
            if (documents.contains(view) && documents.at(view).serial == serial && scene().contains(host))
                scene().invalidate(host);
        return true;
    }
    return false;
}
void App::service_parked() {
    if (parked.empty())
        return;
    auto ready = [](auto& f) { return f.valid() && f.wait_for(std::chrono::seconds(0)) == std::future_status::ready; };
    const auto minimum = preferences_.saved_minimum_width;
    bool warming_film = !requested.empty();
    for (auto& [serial, s] : parked) {
        const auto busy = s.busy();
        try {
#ifndef RETAS_MOBILE
            if (s.sdk_session)
                s.sdk_session->maintain();
#endif
            if (ready(s.autosave.media))
                s.poll_media_save(minimum);
            if (ready(s.autosave.score))
                s.poll_sheet(minimum);
            if (ready(s.autosave.job)) {
                auto result = s.autosave.job.get();
                auto clean = SessionArchive::finish(s.project, result);
                saved_checkpoint(s, result);
                if (!result.published || !clean || !result.error.empty())
                    s.autosave.captured = {};
                s.checkpoint_notice(result);
                if (!result.error.empty())
                    s.last_notice = s.recovery_notice() + "  " + s.save_error;
            }
            if (ready(s.work_job)) {
                try {
                    s.project.finish_production(s.work_job.get());
                } catch (const std::exception& e) {
#ifndef RETAS_MOBILE
                    if (s.sdk_session)
                        s.sdk_session->published(s.project, e.what());
#endif
                    throw;
                }
#ifndef RETAS_MOBILE
                if (s.sdk_session)
                    s.sdk_session->published(s.project);
#endif
                if (s.work_view)
                    s.assignment_filters.erase(s.work_view);
                s.work_view = 0;
                s.work_notice.clear();
                s.last_notice = tr("work.saved") + utf8(s.project.production_path().filename());
            }
            if (!s.saving.empty())
                s.poll_saved(minimum);
            if (ready(s.exporting)) {
                s.exporting.get();
                s.last_notice = tr("spider.imageDone");
            }
            if (ready(s.cut.job)) {
                s.cut.spider_job = s.cut.clip_job = s.cut.saving_original = false;
                auto backup = std::exchange(s.cut.local_backup, false);
                auto result = s.cut.job.get();
                if (backup) {
                    s.recovery = Recovery::Local;
                    s.last_notice = tr("save.backedUp") + utf8(result.project_file);
                    continue;
                }
                s.cut.completed = result.project_file;
                s.cut.missing = result.missing_labels;
                if (result.working) {
                    s.project.finish_cut(std::move(result));
                    saved_artwork(s, s.cut.completed);
                    if (!s.project.modified())
                        s.clear_write_error();
                    s.last_notice = tr("cut.saved") + utf8(s.cut.completed.filename());
                } else
                    s.last_notice = tr("cut.delivered") + utf8(s.cut.completed.filename());
            }
            if (ready(s.xview.adding)) {
                auto count = s.project.attach_drawings(s.xview.adding.get());
                s.project.seek_display(s.bank, s.track, s.frame);
                s.last_notice = tr("xsheet.created") + std::to_string(count);
            }
            if (s.cut.save_again && !s.writing() && !s.xview.adding.valid() && !s.cut.job.valid()) {
                s.cut.save_again = false;
                if (s.project.spider_file()) {
                    s.cut.work_save = s.cut.spider_job = true;
                    s.cut.job = s.project.publish_spider(s.project.source_path(), true, s.stored_profile(), false,
                                                         false, s.spider_thumbnail());
                } else if (s.project.clip_file()) {
                    s.cut.clip_job = s.cut.work_save = true;
                    s.cut.job = s.project.publish_clip(s.project.source_path(), s.bank, true, s.stored_profile());
                } else if (auto path = s.project.picture_target(); !path.empty()) {
                    s.cut.work_save = true;
                    if (path == s.project.import_origin())
                        s.cut.job = s.project.publish_psd();
                    else {
                        s.cut.spider_job = true;
                        s.cut.job = s.project.publish_spider(path, true, s.stored_profile(), false, false,
                                                             s.spider_thumbnail());
                    }
                } else if (s.project.packed() || s.project.edited_pictures() || s.project.first_sheet_pending() ||
                           ((s.project.pending_relocations() || s.project.timeline_count() > 1) &&
                            !s.project.sheet_path().empty())) {
                    s.cut.work_save = true;
                    s.cut.job =
                        s.project.publish_cut(s.project.source_path(), s.bank, true, minimum, s.stored_profile());
                } else
                    s.prepare_batch({}, minimum);
            }
            if (ready(s.checking)) {
                auto results = s.checking.get();
                for (auto& r : results)
                    if (s.checking_serial == serial) {
                        if (!r.error.empty()) {
                            s.last_notice = r.error;
                            continue;
                        }
                        if (!r.id)
                            s.project.pin(std::move(r.snapshot), std::move(r.path));
                        else if (s.project.notify_version(r.id, std::move(r.snapshot)))
                            s.last_notice = tr("references.new_version_available_kept_the_pinned_reference");
                    }
            }
        } catch (const std::exception& e) {
            s.fail_saves(e);
        }
        if (ready(s.warming)) {
            try {
                auto result = s.warming.get();
                if (result && !s.motion_cancel.stop_requested())
                    s.warmed = std::move(result);
            } catch (const std::exception& e) {
                if (!s.motion_cancel.stop_requested())
                    s.exposure_error = tr(e.what());
            }
        }
        if (busy != s.busy())
            rebuild = true;
        // Never create a second pool per project. Foreground packets can
        // preempt this single shared film queue, and all projects share limits.
        if (!warming_film && !s.background_paused && preferences_.film_cache && s.requested.empty() && !gesture &&
            !playing && !motion && !opts.cache_bytes) {
            for (auto& d : s.project.drawings()) {
                if (s.prepared.contains(d.id))
                    continue;
                if (!preferences_.cache_policy.all_tracks && s.project.active_id() &&
                    (s.project.active().track != d.track || s.project.active().bank != d.bank))
                    continue;
                const auto& base = d.document->data.base;
                RenderKey key{s.project.key(d.id),
                              {0, 0, base.width(), base.height()},
                              false,
                              preferences_.canvas_antialias,
                              ThumbnailRequest{400, 320, d.id != s.project.active_id(), false, false, false, true}};
                renderer.submit(key, *d.document, false);
                s.requested.emplace(d.id, key);
                break;
            }
        }
        warming_film |= !s.requested.empty();
    }
}
}  // namespace retas::studio
