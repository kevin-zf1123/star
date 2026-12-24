#include "app.hpp"
#include <SDL3/SDL_clipboard.h>
#include <algorithm>
#include <locale>
#include <sstream>
#include <numbers>
#include <cmath>
#include <cstdio>

namespace retas::studio {
namespace {
constexpr ui::Id task_status = 18401, task_activity = 18402;
std::string size_label(std::uint64_t bytes) {
    char result[48];
    std::snprintf(result, sizeof(result), "%.1f MiB", bytes / (1024. * 1024.));
    return result;
}
struct Row {
    std::string label, info;
    double progress{};
};
std::array<Row, 3> rows(const App& app) {
    auto n = app.project.drawings().size();
    const auto stats = app.frames ? app.frames->stats() : CacheStats{};
    const auto bytes = stats.exposures;
    auto r = app.preview_usage();
    auto ready = app.motion_ready ? app.motion_ready->load() : 0;
    std::size_t dirty = std::ranges::count_if(app.project.drawings(),
                                              [](auto& d) { return !d.reference_only && d.document->modified(); });
    auto jobs = app.saving.size() + app.autosave.job.valid() + app.autosave.score.valid() + app.cut.job.valid() +
                app.brush_book.saving.valid() + app.work_job.valid();
    return {{{tr("tasks.motion"),
              std::to_string(ready) + " / " + std::to_string(app.motion_total) + "    " + tr("tasks.hit") + " " +
                  std::to_string(app.exposure_hits + (app.motion_reused ? app.motion_reused->load() : 0)) + "    " +
                  size_label(bytes),
              app.motion_total ? double(ready) / app.motion_total : 0.},
             {tr("tasks.film"),
              std::to_string(r.thumbnails) + " / " + std::to_string(n) + "    " +
                  size_label(r.full_bytes + r.thumbnail_bytes + r.sparse_bytes),
              n ? double(r.thumbnails) / n : 0.},
             {tr("tasks.writes"),
              tr("tasks.active") + " " + std::to_string(jobs) + "     " + tr("tasks.pending") + " " +
                  std::to_string(app.save_batch.size()) + "     " + tr("tasks.dirty") + " " + std::to_string(dirty),
              -1}}};
}
std::vector<std::string> activity(const App& a) {
    std::vector<std::string> items;
    auto push = [&](std::string s, const std::string& name = "") {
        items.push_back(tr(s) + (name.empty() ? "" : "  ·  " + name));
    };
    if (a.frames) {
        const auto cache = a.frames->stats();
        if (cache.errors)
            push("cache.errors", std::to_string(cache.errors));
        if (cache.queued)
            push("cache.loading", std::to_string(cache.queued));
    }
    if (!a.save_error.empty())
        push("tasks.failure", a.save_error);
    if (!a.exposure_error.empty())
        push("tasks.failure", a.exposure_error);
    if (!a.brush_book.notice.empty())
        push("tasks.failure", a.brush_book.notice);
    for (auto& [id, c] : a.cache)
        if (!c.error.empty())
            push("tasks.failure", a.project.drawing(id).name + "  " + tr(c.error));
    if (a.shadows.busy())
        push("shadow.syncing", std::to_string(a.shadows.pending.size() + bool(a.shadows.active)));
    if (a.file_view.writing.valid())
        push("files.in_progress", std::to_string(a.file_view.pending.size()));
    if (a.finish_job.writing.valid()) {
        const auto& job = *a.finish_job.progress;
        push("finish.task", std::to_string(job.done.load()) + " / " + std::to_string(job.total));
    }
    if (a.movies.busy()) {
        const auto job = a.movies.status();
        push("movie.task", std::to_string(job->frames.load()) + " / " + std::to_string(job->total));
    }
    if (a.autosave.job.valid())
        push("tasks.session");
    if (a.autosave.score.valid())
        push("tasks.sheet");
    if (a.cut.job.valid())
        push("tasks.cut");
    if (a.printer.prepare.valid())
        push("print.preparing");
    if (a.batch.job.valid())
        push("key_manager.batch", std::to_string(a.batch.progress->load()) + " / " + std::to_string(a.batch.total));
    if (a.work_job.valid())
        push("work.writing");
    if (a.brush_book.saving.valid())
        push("tasks.brush");
    if (a.warming.valid())
        push("tasks.preparing");
    for (auto& [id, s] : a.saving)
        push("tasks.active", a.project.drawing(id).name);
    for (auto& [id, path] : a.save_batch)
        push("tasks.pending", a.project.drawing(id).name);
    for (auto& [id, key] : a.requested)
        push("tasks.preview", a.project.drawing(id).name);
    for (auto& [_, s] : a.parked) {
        auto title = a.project_label(s);
        if (!s.save_error.empty() || !s.exposure_error.empty())
            push("tasks.failure", title + "  " + (s.save_error.empty() ? s.exposure_error : s.save_error));
        if (s.busy())
            push("tasks.writes", title + "  " + std::to_string(s.saving.size() + s.save_batch.size()));
        if (s.warming.valid() && s.motion_ready)
            push("tasks.motion",
                 title + "  " + std::to_string(s.motion_ready->load()) + " / " + std::to_string(s.motion_total));
        if (!s.requested.empty())
            push("tasks.film", title + "  " + std::to_string(s.prepared.size()) + " / " +
                                   std::to_string(s.project.drawings().size()));
    }
    if (items.empty())
        push(a.background_paused ? "tasks.held" : "tasks.idle");
    return items;
}
}  // namespace
std::string App::memory_text() const {
    auto n = usage.total();
    if (!n)
        return tr("memory.title") + "  —";
    char label[48];
    const double mib = double(*n) / (1024. * 1024.);
    if (mib >= 1024)
        std::snprintf(label, sizeof(label), "%.2f GiB", mib / 1024.);
    else
        std::snprintf(label, sizeof(label), "%.0f MiB", mib);
    return tr("memory.title") + "  " + label;
}
void App::sample_memory() {
    const auto now = Clock::now();
    // Updating the memory label can rasterize new text and invalidate the
    // glass behind the entire strip. Sample after the stroke has settled.
    if (gesture || now < memory_tick || (!scene().contains(MemoryUsage) && panels.all(task_status).empty()))
        return;
    memory_tick = now + std::chrono::seconds(1);
    usage = process_memory();
    if (scene().contains(MemoryUsage))
        scene().set_text(MemoryUsage, memory_text());
    redraw(18412);
}
void App::update_tasks() {
    sample_memory();
    if (panels.all(task_status).empty())
        return;
    auto values = rows(*this);
    auto pending = activity(*this);
    std::string next;
    for (auto& row : values)
        next += row.info + "\n";
    for (auto& text : pending)
        next += text + "\n";
    if (next == task_summary)
        return;
    task_summary = std::move(next);
    redraw(23640);
    redraw(23890);
    redraw(task_status);
    // Each view owns its own scroll and size. Rebuild rows only if the
    // number changes; counters advance without releasing pointer capture.
    for (auto id : panels.all(task_activity))
        if (scene().contains(id)) {
            auto bounds = scene().get(id).bounds;
            if (bounds.h != pending.size() * 24.f)
                rebuild = true;
            else
                scene().invalidate(id);
        }
}
void App::save_notice(ui::Rect v) {
    if (home.visible || save_error.empty())
        return;
    const auto w = std::min(520.f, std::max(80.f, v.w - 24));
    const float y = panels.layout.liquid ? std::max(v.y + 9, liquid.safe.y + 8) : v.y + 7;
    ui::Widget notice{18440, 0, ui::Kind::Button, {v.x + (v.w - w) * .5f, y, w, 36}, 12};
    notice.plain = true;
    notice.tip = recovery_notice() + "\n" + utf8(save_target) + "\n" + save_error;
    notice.accessible_name = notice.tip;
    notice.paint = [this](auto& p, ui::Rect r) {
        const auto ink = ui::Color::rgb(0xffffff);
        p.box(r, ui::Color::rgb(0x932e25, .97f), 8);
        glyph(p, {r.x + 7, r.y, 25, r.h}, Glyph::Info, ink, 17);
        p.text({r.x + 37, r.y, r.w - 65, r.h}, recovery_notice() + "  ·  " + utf8(save_target.filename()), ink, 13);
        glyph(p, {r.x + r.w - 28, r.y, 22, r.h}, Glyph::Forward, ink, 14);
    };
    notice.on_event = [this](auto&, auto, const auto& event) {
        if (event.type != ui::Input::Action)
            return;
        close_popup_panel();
        save_warning = SaveWarning::Options;
        rebuild = true;
    };
    put(std::move(notice));
}
void App::task_panel(ui::Rect b) {
    const float w = std::max(16.f, b.w - 30), half = (w - 5) * .5f;
    float y = 7;
    if (project_serial) {
        label(18458, PanelScroll, {12, y, w, 25}, tr("display.workTime") + "  " + work_duration(), 13);
        y += 29;
    }
    const auto destination = save_error.empty() ? write_destination() : save_target;
    if (!destination.empty() || !save_error.empty()) {
        const auto path = utf8(destination);
        const auto info = tr(project.spider_file()   ? "spider.file"
                             : project.clip_file()   ? "save.clip"
                             : project.packed()      ? "save.archive"
                             : project.working_cut() ? "save.folderWrite"
                                                     : "save.separate");
        ui::Widget file{18441, PanelScroll, ui::Kind::Button, {11, y, w, 58}};
        file.tip = tr("save.record") + "\n" + path;
        file.accessible_name = info + " " + path;
        file.paint = [this, path, info, destination](auto& p, ui::Rect r) {
            auto c = ui::palette(scene().theme());
            glyph(p, {r.x + 6, r.y + 2, 25, 28},
                  project.packed() || project.clip_file() || project.spider_file() ? Glyph::File : Glyph::Folder,
                  c.secondary, 17);
            p.text({r.x + 35, r.y + 3, r.w - 62, 26}, info + "  ·  " + utf8(destination.filename()), c.ink, 13);
            glyph(p, {r.x + r.w - 26, r.y + 5, 20, 22}, Glyph::Duplicate, c.secondary, 14);
            p.text({r.x + 9, r.y + 29, r.w - 18, 25}, path, c.secondary, 11);
        };
        file.on_event = [this, path](auto&, ui::Id, const auto& e) {
            if (e.type == ui::Input::Action && !path.empty() && SDL_SetClipboardText(path.c_str()))
                message(tr("save.copied"));
        };
        put(std::move(file));
        y += 64;
        if (!save_error.empty()) {
            label(18442, PanelScroll, {12, y, w - 2, 28}, recovery_notice(), 12);
            y += 30;
            // Wrap long OS messages on complete UTF-8 sequences.
            const auto limit = std::max(10, int((w - 5) / 12));
            auto detail = save_error;
            std::size_t start = 0;
            for (unsigned row = 0; row < 6 && start < detail.size(); ++row) {
                auto at = start;
                int count{};
                while (at < detail.size() && count < limit) {
                    auto c = static_cast<unsigned char>(detail[at++]);
                    if ((c & 0xc0) != 0x80)
                        ++count;
                }
                while (at < detail.size() && (static_cast<unsigned char>(detail[at]) & 0xc0) == 0x80)
                    ++at;
                label(18443 + row, PanelScroll, {12, y, w - 2, 19}, detail.substr(start, at - start), 12);
                start = at;
                y += 19;
            }
            y += 4;
            button(18449, PanelScroll, {11, y, half, 32}, tr("save.retry"), [this] { save_all(); }, false, !busy());
            button(
                18450, PanelScroll, {16 + half, y, half, 32}, tr("save.copy"), [this] { save_separately(); }, false,
                !busy() && (project.sheet() || project.editable()));
            y += 40;
        }
    }
    if (finish_job.progress) {
        finish_status(PanelScroll, {11, y, w, 62});
        y += 67;
    }
    if (movies.status()) {
        movie_status(PanelScroll, {11, y, w, 62});
        y += 67 + float(movies.size() > 1 ? movies.size() - 1 : 0) * 30;
    }
    ui::Widget memory{18412, PanelScroll, ui::Kind::Canvas, {11, y, w, 72}};
    memory.tip = tr("memory.tip");
    memory.paint = [this](auto& p, ui::Rect b) {
        auto c = ui::palette(scene().theme());
        auto line = [&](float y, std::string title, std::string bytes) {
            p.text({b.x, b.y + y, b.w, 22}, title, c.secondary, 12);
            p.text({b.x, b.y + y, b.w, 22}, bytes, c.ink, 12, ui::Align::Right);
        };
        auto text = [](auto n) { return n ? size_label(*n) : std::string("—"); };
        line(0, tr("memory.title"), text(usage.total()));
        line(22, tr("memory.main"), text(usage.application));
#ifdef RETAS_MOBILE
        p.text({b.x, b.y + 44, b.w, 22}, tr("memory.embedded"), c.secondary, 11);
#else
        line(44, tr("memory.renderer") + " × " + std::to_string(usage.worker_count), text(usage.renderers));
#endif
    };
    put(std::move(memory));
    y += 76;
    ui::Widget status{task_status, PanelScroll, ui::Kind::Canvas, {11, y, w, 160}};
    status.paint = [this](auto& p, ui::Rect r) {
        auto c = ui::palette(scene().theme());
        float y = r.y;
        for (auto& row : rows(*this)) {
            p.text({r.x, y, r.w, 21}, row.label, c.ink, 13);
            p.text({r.x, y + 22, r.w, 19}, row.info, c.secondary, 11);
            if (row.progress >= 0) {
                p.box({r.x, y + 45, r.w, 4}, c.edge, 2);
                if (row.progress > 0)
                    p.box({r.x, y + 45, r.w * float(std::min(1., row.progress)), 4}, c.accent, 2);
            }
            y += 56;
        }
    };
    put(std::move(status));
    y += 164;
    auto remember = [this] {
        if (!opts.settings.empty() && !settings_error)
            preferences_.save(opts.settings);
        rebuild = true;
    };
    label(18403, PanelScroll, {11, y, w, 20}, tr("tasks.motion"), 12);
    y += 21;
    dropdown(18404, PanelScroll, {11, y, w, 29}, {tr("tasks.off"), tr("tasks.near"), tr("tasks.all")},
             preferences_.exposure_cache, [this, remember](auto n) {
                 set_exposure_mode(unsigned(n));
                 remember();
             });
    y += 34;
    label(18405, PanelScroll, {11, y, w, 20}, tr("tasks.film"), 12);
    y += 21;
    dropdown(18406, PanelScroll, {11, y, w, 29}, {tr("tasks.off"), tr("tasks.pin"), tr("tasks.keep")},
             !preferences_.film_cache         ? 0
             : preferences_.keep_all_previews ? 2
                                              : 1,
             [this, remember](auto n) {
                 preferences_.film_cache = n != 0;
                 keep_previews(n == 2);
                 remember();
             });
    y += 37;
    button(
        18407, PanelScroll, {11, y, half, 30}, tr(background_paused ? "tasks.resume" : "tasks.pause"),
        [this] {
            background_paused = !background_paused;
            if (background_paused && !motion && warming.valid())
                motion_cancel.request_stop();
            rebuild = true;
        },
        background_paused, true, tr("tasks.cancel"));
    button(
        18408, PanelScroll, {16 + half, y, half, 30}, tr("tasks.now"), [this] { save_all(); }, false,
        !dialog && !opening.valid());
    y += 35;
    button(18409, PanelScroll, {11, y, half, 29}, tr("tasks.restart"), [this] {
        for (auto& [id, c] : cache)
            if (!c.error.empty()) {
                c.error.clear();
                c.key = {};
                prepared.erase(id);
                request(id, true);
            }
        if (!exposure_error.empty())
            clear_exposures();
        background_paused = false;
        rebuild = true;
    });
    button(18410, PanelScroll, {16 + half, y, half, 29}, tr("tasks.previews"),
           [this] { modal_previews = rebuild = true; });
    y += 39;
    label(18411, PanelScroll, {11, y, w, 22}, tr("tasks.current"), 13);
    y += 24;
    float h = 24.f * activity(*this).size();
    ui::Widget list{task_activity, PanelScroll, ui::Kind::Canvas, {11, y, w, h}};
    list.paint = [this](auto& p, ui::Rect r) {
        float y = r.y;
        auto tone = ui::palette(scene().theme());
        for (auto& row : activity(*this)) {
            const bool failed = row.starts_with(tr("tasks.failure"));
            p.text({r.x, y, r.w, 23}, row, failed ? ui::Color::rgb(0xe47765) : tone.secondary, 12);
            y += 24;
        }
    };
    put(std::move(list));
    scroll_panel(PanelScroll, y + h + 9);
}
}  // namespace retas::studio
