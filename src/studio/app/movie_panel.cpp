#include "app.hpp"
#include "../project/cut_io.hpp"
#include "../project/labels.hpp"
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <utility>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Kind;
using ui::Rect;
using State = MovieStatus::State;
std::string frames_text(std::size_t start, std::size_t end) {
    return std::to_string(start + 1) + " – " + std::to_string(end + 1);
}
std::string job_label(const MovieStatus& job) {
    switch (job.state.load()) {
    case State::Pending:
        return tr("movie.queued");
    case State::Running:
        return tr("movie.writing");
    case State::Publishing:
        return tr("movie.finishing");
    case State::Stopping:
        return tr("movie.stopping");
    case State::Cancelled:
        return tr("movie.cancelled");
    case State::Complete:
        return tr("movie.complete");
    case State::Failed:
        return tr("movie.failed");
    }
    return {};
}
std::string proposed(const Project& project, const MovieDialog& d) {
    auto stem = movie_basename(project, d.source().visible_tracks(), d.draft);
    const auto ext = ascii_lower(utf8(path_of(stem).extension()));
    if (ext == ".mp4" || ext == ".avi" || ext == ".mkv" || ext == ".gif" || ext == ".apng" || ext == ".webp")
        stem.resize(stem.size() - ext.size());
    if (d.recording && d.draft.base.empty())
        stem += "-recording";
    return stem + std::string(media::movie_extension(d.draft.format));
}
}  // namespace
void App::open_movie(bool settings, bool from_playback, std::optional<media::MovieFormat> preset) {
    if (dialog || gesture || opening.valid())
        return;
    const bool can_record = recording && recording->ready() && (recording->count() || recording->waiting());
    if (!settings && !project.sheet() && (!can_record || (preset && media::animation(*preset)))) {
        message(tr("motion.open_a_timing_sheet_first"));
        return;
    }
    try {
        MovieDialog state;
        state.serial = project_serial;
        state.draft = preferences_.video_export;
        state.recording = !settings && !project.sheet();
        if (preset)
            state.draft.format = *preset;
        else if (media::animation(state.draft.format))
            state.draft.format = media::MovieFormat::Mp4;
        if (state.recording)
            state.draft.format = media::MovieFormat::Mp4;
        auto& output = state.draft.output;
        auto text = [](unsigned n) { return n ? std::to_string(n) : std::string{}; };
        state.numbers = {text(output.width), text(output.height), text(output.kbps), "", ""};
        if (from_playback)
            state.draft.show_shadow = draft_shadow;
        else if ((motion || state.draft.timeline) && !settings)
            state.draft.show_shadow = preferences_.motion_shadow;
        state.visible = true;
        state.settings = settings;
        state.from_playback = from_playback;
        if (!settings && project.sheet()) {
            auto& data = project.sheet()->data();
            const auto& selection = from_playback ? motion_draft : motion_selection;
            const auto* preset = !from_playback && motion && playing_preset ? &*playing_preset : nullptr;
            state.authored.tracks = preset ? preset->tracks : selection.resolve(data, bank, track, &project.stage());
            collect_playback_layers(state.playback, selection, preset);
            if (state.authored.tracks.empty() && state.playback.tracks.empty())
                throw std::invalid_argument("motion.select_at_least_one_track");
            if (state.source().tracks.empty())
                state.draft.timeline = !state.draft.timeline;
            auto range = std::pair{range_begin, range_end};
            if (from_playback)
                range = motion_draft_range();
            else if (motion)
                range = {playback_first(), playback_last()};
            else if (auto view = playback_timeline(); view && panels.layout.panels.at(view).play_visible) {
                if (auto visible = viewport_range(view))
                    range = *visible;
            }
            state.first = range.first;
            state.last = range.second;
            state.numbers[3] = std::to_string(state.first + 1);
            state.numbers[4] = std::to_string(state.last + 1);
        }
        state.initial = state.draft;
        movie_dialog = std::move(state);
        if (from_playback)
            motion_options = false;
        close_popup_panel();
        rebuild = true;
        if (!settings && !preset && !from_playback && !movie_dialog.draft.ask)
            export_movie();
    } catch (const std::exception& e) {
        if (from_playback && scene().contains(861))
            scene().set_text(861, tr(e.what()));
        else
            message(tr(e.what()));
    }
}
void App::export_movie() {
    auto& d = movie_dialog;
    if (!d.visible || dialog || d.settings || d.serial != project_serial || (!project.sheet() && !d.recording))
        return;
    try {
        const auto& options = d.draft;
        auto begin = options.range || d.custom_range ? d.first : 0;
        auto end = d.recording                       ? 0
                   : options.range || d.custom_range ? d.last
                                                     : std::size_t(project.sheet()->data().general.frame_count - 1);
        if (!d.recording && (begin > end || end >= project.frame_count()))
            throw std::invalid_argument("export.rangeError");
        if (d.recording && (!recording || !recording->ready() || !recording->count()))
            throw std::invalid_argument("record.empty");
        media::Access destination;
        if (!options.directory.empty())
            destination = media::resolve(options.directory, options.bookmark);
        else
            destination.file = default_movie_folder(project);
#ifdef RETAS_MOBILE
        if (destination.file.empty()) {
            const auto* home = std::getenv("HOME");
            if (home && *home) {
                destination.file = path_of(home) / "Documents" / "Exports";
                fs::create_directories(destination.file);
            }
        }
#endif
        auto target = destination.file / cut_io::component(proposed(project, d));
        const auto submit = [this, begin, end, serial = d.serial, scope = destination.scope](fs::path file,
                                                                                             bool number) {
            auto& d = movie_dialog;
            if (d.serial != serial || project_serial != serial || !d.visible)
                return;
            try {
                if (file.empty())
                    return;
                if (!file.has_extension())
                    file += media::movie_extension(d.draft.format);
                if (!number && fs::exists(file))
                    throw std::invalid_argument("movie.exists");
                if (!fs::is_directory(file.parent_path()))
                    throw std::invalid_argument("movie.directory_error");
                if (d.recording) {
                    if (ascii_lower(utf8(file.extension())) != ".mp4")
                        throw std::invalid_argument("movie.format_error");
                    auto item = movies.submit_recording(recording->snapshot(d.draft.output), {file, number, scope},
                                                        tr("record.export"), recording->count());
                    d.visible = false;
                    message(tr("movie.queued") + " · " + utf8(item->file.filename()));
                    rebuild = true;
                    return;
                }
                const auto& source = d.source();
                auto work = MoviePlan::capture(project, source.tracks, begin, end, d.draft, frames, native_audio(),
                                               source.styles, d.draft.timeline ? &display_stage() : nullptr);
                if (d.draft.timeline) {
                    work.underlay.clear();
                    if (d.draft.underlay)
                        for (const auto& track : preview_media()) {
                            const auto style = video_appearance(track);
                            if (!track.info.video() || track.view != MediaView::Underlay ||
                                !style.visible.value_or(track.visible) || track.opacity <= 0)
                                continue;
                            auto& item = work.underlay.emplace_back(track);
                            item.visible = true;
                            item.opacity *= style.opacity / 100.;
                        }
                    work.transparent_cache |= !work.underlay.empty();
                    std::erase_if(work.sound, [&](auto& item) { return item.id && !stage_video(item.id); });
                }
                work.artwork.accelerate = preferences_.gpu_exposures;
                auto item = movies.submit(std::move(work), {file, number, scope}, opts.worker, opts.threads);
                d.visible = false;
                message(tr("movie.queued") + " · " + utf8(item->file.filename()));
                rebuild = true;
            } catch (const std::exception& e) {
                d.error = tr(e.what());
                rebuild = true;
            }
        };
        if (options.ask || !target.is_absolute()) {
            dialog = true;
            window->save_file(utf8(target), [this, submit](auto name) {
                dialog = false;
                if (!name.empty())
                    submit(path_of(name), false);
                rebuild = true;
            });
        } else
            submit(target, true);
    } catch (const std::exception& e) {
        d.error = tr(e.what());
        rebuild = true;
    }
}
void App::poll_movies() {
    auto done = movies.poll();
    if (!done)
        return;
    message(job_label(*done) + " · " + (done->error.empty() ? utf8(done->file) : tr(done->error)));
    rebuild = true;
}
void App::movie_status(Id parent, Rect area) {
    auto current = movies.status();
    if (!current)
        return;
    const float w = std::min(69.f, area.w * .37f);
    ui::Widget row{23640, parent, Kind::Canvas, area};
    row.tip = utf8(current->file);
    row.paint = [this, current, w](auto& p, Rect r) {
        auto c = ui::palette(scene().theme());
        auto prefix = job_label(*current);
        if (!current->title.empty())
            prefix += " · " + current->title;
        p.text({r.x, r.y, r.w - w - 4, 24}, prefix, c.ink, 13);
        const auto count = current->frames.load();
        const auto phase = current->state.load();
        std::string line = phase == State::Complete ? utf8(current->file)
                           : phase == State::Failed ? tr(current->error)
                                                    : std::to_string(count) + " / " + std::to_string(current->total) +
                                                          " · " + utf8(current->file.filename());
        p.text({r.x, r.y + 26, r.w, 23}, line, phase == State::Failed ? ui::Color::rgb(0xe67665) : c.secondary, 11);
        p.box({r.x, r.y + 52, r.w, 4}, c.edge, 2);
        if (count && current->total)
            p.box({r.x, r.y + 52, r.w * float(count) / current->total, 4}, c.accent, 2);
    };
    put(std::move(row));
    if (movies.busy()) {
        float top = area.y;
        for (auto& job : movies.jobs()) {
            if (job != current)
                label(dynamic_id++, parent, {area.x, top, area.w - w - 4, 26},
                      job_label(*job) + " · " + utf8(job->file.filename()), 12);
            button(
                job == current ? 23641 : dynamic_id++, parent, {area.x + area.w - w, top, w, 26}, tr("dialogs.cancel"),
                [this, job] {
                    job->stop();
                    rebuild = true;
                },
                false, job->state == State::Pending || job->state == State::Running);
            top += job == current ? 66 : 30;
        }
    } else
        icon(
            23642, parent, {area.x + area.w - 27, area.y, 26, 26}, Glyph::Close, tr("dialogs.off"),
            [this] {
                movies.clear_result();
                rebuild = true;
            },
            false, true, 14);
}

void App::movie_panel(Rect screen) {
    auto& d = movie_dialog;
    auto& m = d.draft;
    const auto w = std::min(624.f, screen.w - 24), h = std::min(718.f, screen.h - 24);
    auto close = [this] {
        if (dialog)
            return;
        if (movie_dialog.settings)
            modal_settings = true;
        if (movie_dialog.from_playback)
            motion_options = true;
        movie_dialog.visible = false;
        rebuild = true;
    };
    ui::Widget panel{Dlg, 0, Kind::Modal, {(screen.w - w) / 2, (screen.h - h) / 2, w, h}, 32};
    panel.radius = 18;
    panel.translucent = preferences_.placement != GlassPlacement::Off;
    settings_modal(std::move(panel), 23601,
                   [this, close] {
                       request_settings_exit(SettingsArea::Movie, movie_dialog.draft != movie_dialog.initial,
                                             [this, close](SettingsChoice choice) {
                                                 if (choice != SettingsChoice::Discard) {
                                                     auto prefs = preferences_;
                                                     prefs.video_export = movie_dialog.draft;
                                                     apply_preferences(SettingsArea::Movie, std::move(prefs), choice);
                                                 }
                                                 close();
                                             });
                   },
                   {w - 48, 10, 30, 30});
    label(23600, Dlg, {20, 10, w - 80, 34},
          tr(d.settings                   ? "movie.settings"
             : media::animation(m.format) ? "export.animation"
                                          : "movie.title"),
          19);
    const float inner = w - 40;
    const float field = inner - 118;
    constexpr Id body = 23602;
    put({body, Dlg, Kind::Group, {16, 52, w - 26, h - 118}});
    const float x = 4;
    auto title = [&](float y, const char* key) { label(dynamic_id++, body, {x, y, 111, 31}, tr(key), 13); };
    title(0, "movie.format");
    const auto part = (field + 5) / 3;
    const bool animated = media::animation(m.format);
    const auto start_format = animated ? 3u : 0u;
    for (unsigned i = 0; i < 3; ++i) {
        button(
            23603 + i, body, {x + 118 + i * part, 0, part - 5, 32},
            std::array{"MP4", "AVI", "MKV", "GIF", "WebP", "APNG"}[i + start_format],
            [this, i, start_format] {
                movie_dialog.draft.format = media::MovieFormat(i + start_format);
                if (i + start_format != 0)
                    movie_dialog.draft.output.encoder = media::Encoder::Automatic;
                movie_dialog.error.clear();
                rebuild = true;
            },
            unsigned(m.format) == i + start_format, !d.recording || i == 0);
    }
    title(42, "movie.source");
    const auto half = (field - 6) / 2;
    const bool record_available =
        !d.settings && !animated && recording && recording->ready() && (recording->count() || recording->waiting());
    const auto source_width = record_available ? part - 5 : half;
    for (int i = 0; i < 2; ++i) {
        const bool timeline = i != 0;
        button(
            23624 + i, body, {x + 118 + i * (source_width + 6), 42, source_width, 31},
            tr(timeline ? "movie.timeline" : "movie.authored"),
            [this, timeline] {
                auto& state = movie_dialog;
                if (timeline && !state.draft.timeline && !state.settings)
                    state.draft.show_shadow = state.from_playback ? draft_shadow : preferences_.motion_shadow;
                state.draft.timeline = timeline;
                state.recording = false;
                state.error.clear();
                rebuild = true;
            },
            !d.recording && m.timeline == timeline, d.settings || !(timeline ? d.playback : d.authored).tracks.empty(),
            tr(timeline ? "movie.timeline_hint" : "movie.authored_hint"));
    }
    if (record_available)
        button(
            23630, body, {x + 118 + 2 * (source_width + 6), 42, source_width - 2, 31}, tr("record.title"),
            [this] {
                movie_dialog.recording = true;
                movie_dialog.draft.format = media::MovieFormat::Mp4;
                movie_dialog.error.clear();
                rebuild = true;
            },
            d.recording);
    title(83, "movie.range");
    auto range = tr("movie.range_play");
    if (!d.settings)
        range += " · " + frames_text(d.first, d.last);
    button(
        23606, body, {x + 118, 83, half, 31}, tr(m.timeline ? "movie.range_all_frames" : "movie.range_full"),
        [this] {
            movie_dialog.draft.range = false;
            movie_dialog.custom_range = false;
            rebuild = true;
        },
        !m.range && !d.custom_range, !d.recording);
    button(
        23607, body, {x + 124 + half, 83, half, 31}, range,
        [this] {
            movie_dialog.draft.range = true;
            movie_dialog.custom_range = false;
            rebuild = true;
        },
        m.range && !d.custom_range, !d.recording);
    auto toggle = [&](Id id, Rect box, const char* key, bool MoviePreferences::* member, bool enabled = true) {
        button(
            id, body, box, tr(key),
            [this, member] {
                auto& opt = movie_dialog.draft;
                opt.*member = !(opt.*member);
                movie_dialog.error.clear();
                rebuild = true;
            },
            m.*member, enabled);
    };
    title(124, "movie.media");
    toggle(23608, {x + 118, 124, part - 5, 31}, "movie.include_sound", &MoviePreferences::sound,
           !d.recording && !animated);
    toggle(23609, {x + 118 + part, 124, part - 5, 31}, "movie.include_video", &MoviePreferences::underlay,
           !d.recording);
    toggle(23623, {x + 118 + 2 * part, 124, part - 5, 31}, "motion.shadow_short", &MoviePreferences::show_shadow,
           !d.recording);
    title(165, "movie.filename");
    ui::Widget name{23610, body, Kind::TextField, {x + 118, 165, field, 31}, 0, m.base};
    name.accessible_name = tr("movie.filename");
    name.on_event = [this](auto& s, Id id, const auto& e) {
        if (e.type == ui::Input::Change) {
            movie_dialog.draft.base = s.get(id).text;
            movie_dialog.error.clear();
            if (s.contains(23617))
                s.set_text(23617, proposed(project, movie_dialog));
        }
    };
    put(std::move(name));
    title(206, "movie.tags");
    toggle(23611, {x + 118, 206, part - 5, 30}, "movie.tag_folder", &MoviePreferences::folder);
    toggle(23612, {x + 118 + part, 206, part - 5, 30}, "movie.tag_layers", &MoviePreferences::layers);
    toggle(23613, {x + 118 + 2 * part, 206, part - 5, 30}, "movie.tag_lo", &MoviePreferences::lo);
    const auto directory = m.directory.empty() ? default_movie_folder(project) : m.directory;
    title(247, "movie.location");
    button(
        23614, body, {x + 118, 247, field - 36, 31}, m.directory.empty() ? tr("movie.same_folder") : utf8(m.directory),
        [this] {
            if (dialog)
                return;
            dialog = true;
            window->open_folder([this](std::string path) {
                dialog = false;
                if (!path.empty() && movie_dialog.visible) {
                    auto& prefs = movie_dialog.draft;
                    prefs.directory = path_of(path);
                    prefs.bookmark = media::bookmark(prefs.directory);
                    movie_dialog.error.clear();
                }
                rebuild = true;
            });
        },
        false, true, utf8(directory));
    icon(23615, body, {inner - 26, 247, 30, 31}, Glyph::Reset, tr("movie.same_folder"), [this] {
        movie_dialog.draft.directory.clear();
        movie_dialog.draft.bookmark.clear();
        rebuild = true;
    });
    title(288, "movie.dest");
    button(
        23616, body, {x + 118, 288, field, 31}, tr(m.ask ? "movie.ask" : "movie.number"),
        [this] {
            movie_dialog.draft.ask = !movie_dialog.draft.ask;
            rebuild = true;
        },
        m.ask);
    auto numeric = [&](unsigned index, float xx, float y, float width, std::string caption) {
        ui::Widget value{23631 + index, body, Kind::TextField, {xx, y, width, 31}, 0, d.numbers[index]};
        value.tip = value.accessible_name = std::move(caption);
        value.on_event = [this, index](auto& s, Id id, const ui::Event& e) {
            if (e.type != ui::Input::Change)
                return;
            auto& d = movie_dialog;
            d.numbers[index] = s.get(id).text;
            if (index >= 3)
                d.custom_range = true;
            d.error.clear();
        };
        put(std::move(value));
    };
    const auto left = x + 118;
    title(329, "export.size");
    numeric(0, left, 329, half - 15, tr("export.width"));
    label(dynamic_id++, body, {left + half - 15, 329, 35, 31}, "×", 14, ui::Align::Center);
    numeric(1, left + half + 20, 329, half - 14, tr("export.height"));
    title(370, "export.scaleMode");
    dropdown(
        23636, body, {left, 370, field, 31},
        {tr("export.nearest"), tr("export.linear"), tr("export.cubic"), tr("export.area"), "Lanczos 3", "Mitchell"},
        unsigned(m.output.filter), [this](auto i) { movie_dialog.draft.output.filter = media::ScaleFilter(i); });
    if (animated) {
        title(411, m.format == media::MovieFormat::APng ? "export.compression" : "export.quality");
        if (m.format != media::MovieFormat::Gif)
            slider(23637, body, {left, 411, field - 99, 31}, 1, 100, m.output.quality,
                   [this](auto v) { movie_dialog.draft.output.quality = unsigned(std::round(v)); });
        else
            label(23637, body, {left, 411, field, 31}, tr("export.gifPalette"), 12);
        if (m.format == media::MovieFormat::WebP)
            button(
                23638, body, {left + field - 94, 411, 94, 31}, tr("export.lossless"),
                [this] {
                    movie_dialog.draft.output.lossless = !movie_dialog.draft.output.lossless;
                    rebuild = true;
                },
                m.output.lossless);
    } else {
        title(411, "export.bitrate");
        numeric(2, left, 411, part, tr("export.rateHelp"));
        std::vector<std::string> choices{tr("export.autoEncoder"), "CPU · MJPEG"};
#if defined(__APPLE__) || defined(_WIN32)
        if (m.format == media::MovieFormat::Mp4)
            choices.push_back(tr("export.hardware"));
#endif
        auto selected = unsigned(m.output.encoder);
        if (selected >= choices.size()) {
            m.output.encoder = media::Encoder::Automatic;
            selected = 0;
        }
        dropdown(23637, body, {left + part + 7, 411, field - part - 7, 31}, std::move(choices), selected,
                 [this](auto i) { movie_dialog.draft.output.encoder = media::Encoder(i); });
    }
    if (!d.settings && !d.recording) {
        button(
            23639, body, {x, 452, 110, 31}, tr("export.customRange"),
            [this] {
                movie_dialog.custom_range = !movie_dialog.custom_range;
                rebuild = true;
            },
            d.custom_range);
        numeric(3, left, 452, half - 15, tr("export.first"));
        numeric(4, left + half + 20, 452, half - 14, tr("export.last"));
        label(dynamic_id++, body, {left + half - 15, 452, 35, 31}, "–", 14, ui::Align::Center);
    } else
        label(23639, body, {x, 452, inner, 31}, tr("export.originalSize"), 12);
    label(23617, body, {x, 489, inner, 24}, proposed(project, d), 14);
    auto description = tr("movie.name_hint");
    if (d.recording)
        description = std::to_string(recording ? recording->count() : 0) + tr("motion.frames") + "60 fps · MP4";
    else if (!d.settings && project.sheet()) {
        auto& meta = project.sheet()->data().general;
        const auto count = m.range ? d.last - d.first + 1 : std::size_t(meta.frame_count);
        description = std::to_string(count) + tr("motion.frames") + std::to_string(meta.fps) + " fps   ·   " +
                      tr("motion.selected_count") + std::to_string(d.source().visible_tracks().size());
        if (!m.sound)
            description += "   ·   " + tr("movie.silent");
        if (project.modified())
            description += "   ·   " + tr("movie.unsaved");
    }
    label(23618, body, {x, 516, inner, 23}, description, 12);
    label(23619, body, {x, 543, inner, 32},
          d.error.empty() ? tr(d.settings ? "movie.save_hint" : "movie.task_hint") : d.error, 12);
    scene().set_vertical_scroll(body, 584, d.scroll, 34);
    const auto save = [this] {
        try {
            auto& d = movie_dialog;
            auto read = [&](unsigned i, unsigned high) {
                const auto& t = d.numbers.at(i);
                if (t.empty())
                    return 0u;
                unsigned value{};
                auto r = std::from_chars(t.data(), t.data() + t.size(), value);
                if (r.ec != std::errc{} || r.ptr != t.data() + t.size() || value > high)
                    throw std::invalid_argument("export.dimensions");
                return value;
            };
            auto& output = d.draft.output;
            output.width = read(0, 65535);
            output.height = read(1, 65535);
            output.kbps = read(2, 1000000);
            if (bool(output.width) != bool(output.height) ||
                std::uint64_t(output.width) * output.height > 128u * 1024 * 1024)
                throw std::invalid_argument("export.dimensions");
            if (!d.recording && d.custom_range && !d.settings) {
                auto a = read(3, project.frame_count()), b = read(4, project.frame_count());
                if (!a || b < a)
                    throw std::invalid_argument("export.rangeError");
                d.first = a - 1;
                d.last = b - 1;
            }
            auto prefs = preferences_;
            prefs.video_export = movie_dialog.draft;
            if (movie_dialog.settings) {
                apply_preferences(SettingsArea::Movie, std::move(prefs),
                                  !opts.settings.empty() && !settings_error ? SettingsChoice::Save
                                                                            : SettingsChoice::Session);
            } else {
                if (!opts.settings.empty() && !settings_error)
                    prefs.save(opts.settings);
                preferences_.video_export = std::move(prefs.video_export);
            }
            return true;
        } catch (const std::exception& e) {
            movie_dialog.error = tr(e.what());
            rebuild = true;
            return false;
        }
    };
    if (!d.settings)
        button(23620, Dlg, {20, h - 49, std::min(w - 278, 167.f), 32}, tr("movie.tasks"), [this] {
            movie_dialog.visible = false;
            show_panel(Panel::Tasks);
            rebuild = true;
        });
    button(23621, Dlg, {w - 247, h - 49, 95, 32}, tr("settings.close"), [this] { dismiss_settings(); });
    button(
        23622, Dlg, {w - 145, h - 49, 125, 32}, tr(d.settings ? "top.save" : "movie.queue"),
        [this, save, close] {
            if (!save())
                return;
            if (movie_dialog.settings)
                close();
            else
                export_movie();
        },
        true, !dialog);
}
}  // namespace retas::studio
