#include "app.hpp"
#include "../project/cut_io.hpp"
#include <memory>
#include <utility>

namespace retas::studio {
void App::attach_recording(ProjectSession& state) {
    state.recording.reset();
    if (!state.project_serial || !window || opts.settings.empty())
        return;
    if (!record_writer)
        record_writer = recording::writer(fs::absolute(opts.settings).parent_path() / "Recordings", window->waker());
    state.recording = std::make_shared<recording::Session>(record_writer, state.project, state.recovery_key);
}
void App::poll_recording() {
    for (auto& [_, item] : parked)
        if (item.recording && item.recording->poll(item.project)) {
            if (auto why = item.recording->error(); !why.empty())
                message(project_label(item) + " · " + tr(why));
        }
    if (!recording || !recording->poll(project))
        return;
    if (auto why = recording->error(); !why.empty())
        message(tr(why));
    // Never rebuild the canvas just to update a counter for a completed frame.
    if (!gesture && !dragging && !scene().captured())
        rebuild = true;
}
ui::MenuItem App::recording_menu() const {
    const bool usable = recording && recording->ready() && !opening.valid();
    const bool has_frames = usable && (recording->count() || recording->waiting() || recording->busy());
    ui::MenuItem group{tr("record.title"), {}, {}, usable};
    group.children = {{tr("record.active"), "RECORD/enable", {}, usable, usable && recording->enabled()},
                      {tr("record.clear"), "RECORD/clear", {}, has_frames},
                      {tr("record.keep"), "RECORD/keep", {}, usable, usable && recording->keep_undone()},
                      {},
                      {tr("record.export"), "RECORD/export", {}, has_frames}};
    return group;
}
void App::recording_action(std::string_view action) {
    if (!recording || !recording->ready() || dialog || opening.valid() || home.visible)
        return;
    if (action == "RECORD/enable") {
        recording->enable(project, !recording->enabled());
        message(tr(recording->enabled() ? "record.started" : "record.stopped"), false);
    } else if (action == "RECORD/keep") {
        recording->keep(!recording->keep_undone());
    } else if (action == "RECORD/clear") {
        cut_page(CutPage::ClearRecording);
    } else if (action == "RECORD/export") {
        auto stem = project.cut_name();
        if (stem.empty() && project.active_id())
            stem = utf8(path_of(project.active().name).stem());
        if (stem.empty())
            stem = "STAR";
        const auto suggested = cut_io::component(stem + "-" + tr("record.title") + ".mp4");
        dialog = true;
        window->save_file(utf8(suggested), [this, serial = project_serial](auto path) {
            dialog = false;
            if (path.empty() || serial != project_serial)
                return;
            try {
                export_recording(path_of(path));
            } catch (const std::exception& ex) {
                message(tr(ex.what()));
            }
        });
    }
    rebuild = true;
}
void App::export_recording(fs::path file) {
    if (!recording || !recording->ready())
        throw std::invalid_argument("record.empty");
    if (!file.has_extension())
        file += ".mp4";
    if (fs::exists(file))
        throw std::invalid_argument("movie.exists");
    auto job = movies.submit_recording(recording->snapshot(), {std::move(file), false},
                                       tr("record.title") + " · " + project_label(*this), recording->count());
    message(tr("movie.queued") + " · " + utf8(job->file.filename()));
    rebuild = true;
}
}  // namespace retas::studio
