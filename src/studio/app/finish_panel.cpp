#include "app.hpp"
#include "../project/cut_io.hpp"
#include "../media/image.hpp"
#include "retas/batch_image_codec.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace retas::studio {
namespace {
using namespace std::chrono_literals;
using ui::Rect;
using ui::Id;
using ui::Kind;
using ui::Widget;
using finish::Group;
using finish::Format;
using finish::VectorMode;
using Category = RasterExportCategory;
constexpr std::array group_title{"film.lo", "film.key", "film.inbetween", "film.bg"};
constexpr std::array names{"finish.cel",    "PNG",  "BMP",         "JPEG", "SGI",
                           "Softimage PIC", "TIFF", "Targa · TGA", "YUV",  "PICT"};
std::string color_text(unsigned value) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "#%06X", value);
    return buffer;
}
std::string decimal(double value) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.6g", value);
    return buf;
}
bool validate(finish::Dialog& dialog) {
    auto& settings = dialog.draft.style.at(std::size_t(dialog.group));
    dialog.error.clear();
    if (settings.change_main) {
        auto str = std::string_view(dialog.color);
        if (str.starts_with('#'))
            str.remove_prefix(1);
        unsigned ink{};
        auto [end, err] = std::from_chars(str.data(), str.data() + str.size(), ink, 16);
        if (str.size() != 6 || err != std::errc{} || end != str.data() + str.size()) {
            dialog.error = tr("layers.bad_hex");
            return false;
        }
        settings.main_color = ink;
    }
    if (settings.vectors == VectorMode::Vector && settings.join) {
        const auto* text = dialog.gap.c_str();
        char* end = nullptr;
        auto value = std::strtod(text, &end);
        if (text == end || *end || !std::isfinite(value) || value <= 0) {
            dialog.error = tr("finish.gap_error");
            return false;
        }
        settings.gap_mm = value;
    }
    return true;
}
std::string status_text(const finish::Job& job) {
    if (job.writing.valid()) {
        if (job.progress->publishing)
            return tr("finish.publishing");
        if (job.progress->stop.stop_requested())
            return tr("movie.stopping");
        return tr("finish.task") + "   " + std::to_string(job.progress->done.load()) + " / " +
               std::to_string(job.progress->total);
    }
    if (!job.error.empty())
        return tr("finish.error") + " · " + job.error;
    if (!job.result)
        return {};
    auto& r = *job.result;
    auto text = tr("finish.done") + " · " + std::to_string(r.pictures) + tr("previews.drawings");
    if (r.core)
        text += "  + TSF";
    if (r.unmatched)
        text += " · " + std::to_string(r.unmatched) + tr("finish.unmatched");
    if (r.nonstandard)
        text += " · " + std::to_string(r.nonstandard) + tr("finish.aliased");
    return text;
}
void load_group(finish::Dialog& d, Group group) {
    d.group = group;
    d.error.clear();
    const auto& style = d.draft.style.at(std::size_t(group));
    d.color = color_text(style.main_color);
    d.gap = decimal(style.gap_mm);
}
finish::Options finish_defaults(const finish::Dialog& d, const finish::Options& stored, bool has_sheet) {
    auto result = d.draft;
    if (!has_sheet) {
        result.exposed = stored.exposed;
        result.enabled = stored.enabled;
        result.core_sheet = stored.core_sheet;
        result.sheet_images = stored.sheet_images;
    }
    return result;
}
}  // namespace

void finish::Dialog::changed() {
    ++preview_generation;
    preview_pending = visible && details && sample;
    preview_stop.request_stop();
    if (!preview_pending) {
        source.reset();
        pinch.reset();
        for (auto& part : detail)
            part.clear();
    }
}
void App::open_finish() {
    if (dialog || opening.valid() || gesture || dragging || helper_drag)
        return;
    if (finish_job.writing.valid()) {
        show_panel(Panel::Tasks);
        return;
    }
    if (project.drawings().empty()) {
        message(tr("finish.no_drawings"));
        return;
    }
    close_popup_panel();
    auto& d = finishing;
    d.visible = true;
    d.scroll = 0;
    d.details = false;
    d.serial = project_serial;
    d.draft = preferences_.finish_export;
    d.name = project.cut_name();
    if (d.name.empty() && project.active_id())
        d.name = utf8(path_of(project.active().name).stem());
    if (d.name.empty())
        d.name = "STAR";
    d.name += "-Finish";
    d.parent.clear();
    d.access.reset();
#ifdef RETAS_MOBILE
    if (auto home = std::getenv("HOME"); home && *home) {
        d.parent = path_of(home) / "Documents" / "Exports";
        fs::create_directories(d.parent);
    }
#endif
    if (d.parent.empty()) {
        auto path = project.packed() ? project.source_path() : project.root();
        if (!path.empty())
            d.parent = path.parent_path();
    }
    if (!d.parent.empty()) {
        const auto base = d.name;
        for (int n = 2; fs::exists(d.parent / path_of(d.name)); ++n)
            d.name = base + "-" + std::to_string(n);
    }
    d.counts = {};
    for (auto& film : project.drawings())
        if (auto group = finish::category(film))
            ++d.counts[std::size_t(*group)];
    bool available = false;
    for (std::size_t i = 0; i < d.counts.size(); ++i)
        available |= d.counts[i] && d.draft.selected[i];
    if (!available) {
        d.draft.selected = {};
        auto it = std::ranges::find_if(d.counts, [](auto n) { return n > 0; });
        if (it != d.counts.end())
            d.draft.selected[it - d.counts.begin()] = true;
    }
    if (!project.sheet()) {
        d.draft.exposed = d.draft.enabled = d.draft.core_sheet = d.draft.sheet_images = false;
    }
    d.initial = d.draft;
    d.names = {};
    load_group(d, Group::Animation);
    d.changed();
    finish_pictures = {};
    rebuild = true;
}
void App::start_finish() {
    auto& d = finishing;
    if (!d.visible || d.serial != project_serial || dialog || finish_job.writing.valid())
        return;
    try {
        if (d.parent.empty())
            throw std::runtime_error("finish.choose");
        auto dest = d.parent / cut_io::component(d.name);
        if (d.draft.zip && ascii_lower(utf8(dest.extension())) != ".zip")
            dest += ".zip";
        if (fs::symlink_status(dest).type() != fs::file_type::not_found)
            throw std::runtime_error("finish.exists");
        if (project.sheet() && d.draft.core_sheet && project.sheet()->data().general.frame_count < 4)
            throw std::runtime_error("finish.short");
        auto plan = finish::Plan::capture(project, d.draft, d.names);
        plan.page = preferences_.page;
        if (d.draft.sheet_images) {
            plan.legend = {tr("cue.dialogue"),
                           tr("cue.camera"),
                           tr("cue.audio"),
                           {tr("cue.text"), tr("cue.arrow"), tr("cue.fade_in"), tr("cue.fade_out"), tr("cue.overlap")},
                           project.media().tracks()};
        }
        auto prefs = preferences_;
        prefs.finish_export = finish_defaults(d, preferences_.finish_export, project.sheet() != nullptr);
        if (!settings_error && !opts.settings.empty())
            prefs.save(opts.settings);
        preferences_.finish_export = prefs.finish_export;
        auto progress = std::make_shared<finish::Progress>();
        progress->total = plan.films.size();
        finish_job = {};
        finish_job.progress = progress;
        finish_job.writing = std::async(std::launch::async, [plan = std::move(plan), dest, progress, lease = d.access,
                                                             wake = window->waker()]() mutable {
            struct Done {
                std::function<void()> wake;
                ~Done() {
                    if (wake)
                        wake();
                }
            } done{wake};
            (void)lease;
            return std::move(plan).write(dest, *progress);
        });
        d.visible = false;
        d.changed();
        d.access.reset();
        finish_pictures = {};
        message(tr("finish.started") + " · " + d.name);
    } catch (const std::exception& e) {
        d.error = tr(e.what());
    }
    rebuild = true;
}
void App::poll_finish() {
    auto& d = finishing;
    if (finish_job.writing.valid() && finish_job.writing.wait_for(0ms) == std::future_status::ready) {
        try {
            finish_job.result = finish_job.writing.get();
        } catch (const std::exception& e) {
            finish_job.error = tr(e.what());
        }
        message(status_text(finish_job));
        rebuild = true;
    }
    if (d.visible && d.serial != project_serial) {
        d.visible = false;
        d.changed();
        finish_pictures = {};
    }
    if (d.preview.valid() && d.preview.wait_for(0ms) == std::future_status::ready) {
        try {
            auto [generation, pair] = d.preview.get();
            const bool dragging_width = scene().captured() == 23833 || scene().captured() == 23838;
            if (d.visible && d.details && generation == d.preview_generation &&
                (!d.preview_pending || dragging_width)) {
                finish_pictures = {std::move(pair.before), std::move(pair.after)};
                d.error = pair.error.empty() ? std::string{} : tr(pair.error);
                set_finish_view(finish_zoom, finish_pan);
                if (scene().contains(23869))
                    scene().set_text(23869, d.error.empty() ? tr("finish.preview_hint") : d.error);
            }
        } catch (const std::exception& e) {
            if (!d.preview_stop.stop_requested() && d.visible && d.details) {
                d.error = tr(e.what());
                finish_pictures = {};
                rebuild = true;
            }
        }
    }
    if (d.visible && d.preview_pending && !d.preview.valid()) {
        d.preview_pending = false;
        if (!validate(d)) {
            finish_pictures[1].reset();
            if (scene().contains(23859))
                scene().invalidate(23859);
            if (scene().contains(23869))
                scene().set_text(23869, d.error);
            return;
        }
        if (!d.source) {
            auto doc = project.drawing(d.sample).document;
            d.source = std::make_shared<finish::Sample>(doc->data, project.encoding(), d.draft.margins);
        }
        d.preview_stop = std::stop_source{};
        d.preview = std::async(std::launch::async,
                               [source = d.source, o = d.draft, g = d.group, stop = d.preview_stop.get_token(),
                                seq = d.preview_generation, wake = window->waker()]() mutable {
                                   struct Done {
                                       std::function<void()> wake;
                                       ~Done() {
                                           if (wake)
                                               wake();
                                       }
                                   } done{wake};
                                   return std::pair{seq, finish::preview(*source, o.style[std::size_t(g)], stop)};
                               });
    }
    poll_finish_detail();
}
void App::finish_status(Id parent, Rect r) {
    auto& job = finish_job;
    const float tools = job.writing.valid() ? 74 : 32;
    Widget result{23890, parent, Kind::Canvas, r};
    result.tip = job.result ? utf8(job.result->directory) : job.error;
    result.paint = [this, tools](auto& p, Rect b) {
        const auto c = ui::palette(scene().theme());
        p.text({b.x, b.y, b.w - tools, b.h * .42f}, status_text(finish_job), c.ink, 13);
        const auto& j = finish_job;
        auto note = j.result ? utf8(j.result->directory) : j.error.empty() ? tr("finish.background") : j.error;
        p.text({b.x, b.y + 25, b.w, 25}, note, j.error.empty() ? c.secondary : c.accent, 12);
        if (j.writing.valid() && j.progress->total) {
            p.box({b.x, b.y + 53, b.w, 4}, c.edge, 2);
            p.box({b.x, b.y + 53, b.w * float(j.progress->done.load()) / j.progress->total, 4}, c.accent, 2);
        }
    };
    put(std::move(result));
    if (job.writing.valid())
        button(
            23891, parent, {r.x + r.w - tools, r.y, tools, 26}, tr("dialogs.cancel"),
            [this] {
                if (!finish_job.progress->publishing)
                    finish_job.progress->stop.request_stop();
                rebuild = true;
            },
            false, !job.progress->publishing && !job.progress->stop.stop_requested());
    else
        icon(23891, parent, {r.x + r.w - tools, r.y, tools, 26}, Glyph::Close, tr("finish.dismiss"), [this] {
            finish_job = {};
            rebuild = true;
        });
}
void App::finish_panel(Rect v) {
    auto& d = finishing;
    auto& o = d.draft;
    const bool details = d.details;
    auto& style = o.style.at(std::size_t(d.group));
    const float w = std::min(details ? 1150.f : 590.f, v.w - 20), h = std::min(details ? 626.f : 601.f, v.h - 20);
    const Rect rect{(v.w - w) * .5f, (v.h - h) * .43f, w, h};
    auto leave = [this] {
        auto& d = finishing;
        if (d.details) {
            d.draft.style[std::size_t(d.group)] = d.previous;
            d.details = false;
        } else {
            d.visible = false;
            d.access.reset();
        }
        d.changed();
        d.error.clear();
        finish_pictures = {};
        rebuild = true;
    };
    Widget pane{Dlg, 0, Kind::Modal, rect, 52};
    pane.radius = 18;
    pane.translucent = preferences_.placement != GlassPlacement::Off;
    settings_modal(std::move(pane), 23801,
                   [this, leave] {
                       auto& edit = finishing;
                       const bool changed =
                           edit.details ? !validate(edit) || edit.draft.style[std::size_t(edit.group)] != edit.previous
                                        : edit.draft != edit.initial;
                       request_settings_exit(SettingsArea::Finish, changed, [this, leave](SettingsChoice choice) {
                           auto& d = finishing;
                           if (choice != SettingsChoice::Discard) {
                               auto prefs = preferences_;
                               const auto index = std::size_t(d.group);
                               if (d.details) {
                                   if (!validate(d)) {
                                       rebuild = true;
                                       return;
                                   }
                                   prefs.finish_export.style[index] = d.draft.style[index];
                               } else {
                                   prefs.finish_export =
                                       finish_defaults(d, prefs.finish_export, project.sheet() != nullptr);
                               }
                               apply_preferences(SettingsArea::Finish, std::move(prefs), choice);
                               if (d.details)
                                   d.previous = d.initial.style[index] = d.draft.style[index];
                           }
                           d.scroll = 0;
                           leave();
                       });
                   },
                   {w - 48, 8, 34, 34});
    label(23800, Dlg, {19, 9, w - 70, 34},
          details ? tr(group_title[std::size_t(d.group)]) + " · " + tr("finish.profile")
                  : tr("key_manager.export_finished_image"),
          19);
    constexpr Id body = 23802;
    const float viewport = h - 118;
    put({body, Dlg, Kind::Group, {16, 49, w - 26, viewport}});
    auto toggle = [&](Id id, Rect b, std::string title, bool on, auto fn, bool enabled = true) {
        Widget check{id, body, Kind::Button, b};
        check.selected = on;
        check.enabled = enabled;
        check.plain = true;
        check.accessible_name = check.tip = title;
        check.paint = [this, on, enabled, title](auto& p, Rect r) {
            auto c = ui::palette(scene().theme());
            auto ink = on ? c.on_accent : enabled ? c.ink : c.secondary;
            if (!enabled)
                ink.a *= .66f;
            Rect mark{r.x + 2, r.y + (r.h - 18) * .5f, 18, 18};
            p.box(mark, on ? c.accent : c.background, 5, on ? c.accent : c.secondary, 1);
            if (on)
                glyph(p, mark, Glyph::Check, c.on_accent, 14);
            p.text({r.x + 27, r.y, r.w - 28, r.h}, title, ink, 13);
        };
        check.on_event = [this, fn](auto&, Id, const auto& e) {
            if (e.type == ui::Input::Action) {
                fn();
                finishing.changed();
                rebuild = true;
            }
        };
        put(std::move(check));
    };
    auto field = [&](Id id, Rect r, std::string value, std::string title, auto fn) {
        Widget input{id, body, Kind::TextField, r, 0, std::move(value)};
        input.accessible_name = title;
        input.on_event = [this, fn](auto& s, auto id, const ui::Event& e) {
            if (e.type == ui::Input::Change) {
                fn(s.get(id).text);
                finishing.changed();
            }
            if (e.type == ui::Input::KeyDown && e.key == ui::Key::Return)
                s.focus(0);
        };
        put(std::move(input));
    };
    const float width = w - 44, half = (width - 12) / 2;
    float extent{};
    if (!details) {
        const float title = std::min(115.f, width * .26f);
        auto heading = [&](Id id, float y, const char* caption) {
            label(id, body, {2, y, title - 4, 32}, tr(caption), 13);
        };
        heading(23803, 0, "finish.type");
        std::vector<std::string> formats;
        std::vector<Format> choices;
        const auto codecs = default_batch_image_codecs();
        for (std::size_t i = 0; i < names.size(); ++i) {
            auto kind = Format(i);
            auto codec = codecs.find(finish::suffix(kind));
            if (!codec || !codec->encode)
                continue;
            choices.push_back(kind);
            formats.push_back(i ? std::string(names[i]) : tr(names[i]));
        }
        auto at = std::ranges::find(choices, o.format);
        if (at == choices.end()) {
            o.format = Format::Tga;
            at = std::ranges::find(choices, o.format);
        }
        dropdown(23804, body, {title, 0, width - title, 32}, formats, at - choices.begin(), [this, choices](auto i) {
            finishing.draft.format = choices.at(i);
            std::map<fs::path, std::string> updated;
            for (auto& [path, name] : finishing.names.individual) {
                auto file = path;
                file.replace_extension(std::string(finish::suffix(finishing.draft.format)));
                updated.emplace(std::move(file), std::move(name));
            }
            finishing.names.individual = std::move(updated);
            rebuild = true;
        });
        heading(23805, 41, "finish.output_name");
        const auto rename_width = std::min(145.f, (width - title) * .42f);
        field(23806, {title, 41, width - title - rename_width - 6, 32}, d.name, tr("finish.output_name"),
              [this](auto text) { finishing.name = std::move(text); });
        button(
            RenameFinish, body, {width - rename_width, 41, rename_width, 32}, tr("files.batch_name"),
            [this] { edit_export_names(); }, !d.names.empty(), true, tr("export.names"));
        heading(23807, 82, "movie.location");
        button(
            23808, body, {title, 82, width - title, 32}, d.parent.empty() ? tr("finish.choose") : utf8(d.parent),
            [this] {
                if (dialog)
                    return;
                dialog = true;
                window->open_folder([this](auto path) {
                    dialog = false;
                    if (!path.empty() && finishing.visible) {
                        try {
                            auto folder = path_of(path);
                            auto resolved = media::resolve(folder, media::bookmark(folder));
                            finishing.parent = resolved.file;
                            finishing.access = std::move(resolved.scope);
                            finishing.error.clear();
                        } catch (const std::exception& e) {
                            finishing.error = tr(e.what());
                        }
                    }
                    rebuild = true;
                });
            },
            false, true, utf8(d.parent));
        const bool no_alpha = finish::opaque(o.format);
        toggle(
            23809, {0, 122, half, 31}, tr("finish.white"), o.white || no_alpha, [&o] { o.white = !o.white; },
            !no_alpha && o.format != Format::Cel);
        const float other = half + 12;
        if (o.format == Format::Tga || o.format == Format::Sgi)
            toggle(23810, {other, 122, half, 31}, tr("finish.rle"), o.compressed,
                   [&o] { o.compressed = !o.compressed; });
        else if (o.format == Format::Png)
            toggle(23810, {other, 122, half, 31}, "16 bit", o.png16, [&o] { o.png16 = !o.png16; });
        else if (o.format == Format::Jpeg) {
            label(23810, body, {other, 122, 85, 30}, tr("finish.quality") + " " + std::to_string(o.jpeg_quality));
            slider(23811, body, {other + 85, 122, half - 85, 31}, 0, 100, o.jpeg_quality, [this](auto v) {
                finishing.draft.jpeg_quality = int(std::lround(v));
                scene().set_text(23810, tr("finish.quality") + " " + std::to_string(finishing.draft.jpeg_quality));
            });
        } else if (o.format == Format::Yuv) {
            dropdown(23810, body, {other, 122, half, 31}, {"NTSC", "PAL", "NTSC · i", "PAL · i"},
                     int(o.pal) + 2 * int(o.interlaced), [&o](auto n) {
                         o.pal = bool(n & 1);
                         o.interlaced = bool(n & 2);
                     });
        }
        label(23812, body, {2, 160, half, 31}, tr("finish.targets"), 15);
        dropdown(23878, body, {other, 160, half, 31}, {tr("save.folder"), "ZIP"}, o.zip, [this](std::size_t i) {
            finishing.draft.zip = i == 1;
            rebuild = true;
        });
        for (unsigned i = 0; i < 4; ++i) {
            float x = (i % 2) * other, y = 197 + 43 * (i / 2);
            const auto reserve = std::min(79.f, half * .39f);
            toggle(
                23813 + i, {x, y, half - reserve - 3, 34}, tr(group_title[i]) + "  " + std::to_string(d.counts[i]),
                o.selected[i], [&o, i] { o.selected[i] = !o.selected[i]; }, d.counts[i]);
            button(
                23817 + i, body, {x + half - reserve, y, reserve, 33}, tr("finish.settings"),
                [this, i] {
                    auto& d = finishing;
                    d.scroll = 0;
                    d.details = true;
                    load_group(d, Group(i));
                    d.sample = 0;
                    for (const auto& drawing : project.drawings())
                        if (finish::category(drawing) == d.group && (!d.sample || drawing.id == project.active_id()))
                            d.sample = drawing.id;
                    d.previous = d.draft.style[i];
                    finish_zoom = 1;
                    finish_pan = {};
                    finish_pictures = {};
                    d.changed();
                    rebuild = true;
                },
                false, d.counts[i]);
        }
        const bool sheet = bool(project.sheet());
        label(23821, body, {2, 284, width, 27}, tr("finish.options"), 15);
        toggle(23822, {0, 314, width, 30}, tr("finish.skip_empty"), o.skip_empty,
               [&o] { o.skip_empty = !o.skip_empty; });
        toggle(23823, {0, 346, width, 30}, tr("finish.exposed"), o.exposed, [&o] { o.exposed = !o.exposed; }, sheet);
        toggle(23824, {0, 378, width, 30}, tr("finish.enabled"), o.enabled, [&o] { o.enabled = !o.enabled; }, sheet);
        toggle(
            23825, {0, 410, half, 31}, tr("finish.core"), o.core_sheet, [&o] { o.core_sheet = !o.core_sheet; }, sheet);
        toggle(
            23826, {other, 410, half, 31}, tr("finish.pages"), o.sheet_images,
            [&o] { o.sheet_images = !o.sheet_images; }, sheet);
        toggle(23827, {0, 443, width, 30}, tr("finish.margins"), o.margins, [&o] { o.margins = !o.margins; });
        extent = 480;
    } else {
        const bool stack = width < 715;
        const float controls = stack ? width : std::min(332.f, width * .41f);
        const auto half_control = (controls - 8) * .5f;
        auto redraw = [this] {
            finishing.changed();
            rebuild = true;
        };
        label(23830, body, {1, 0, controls, 25}, tr("finish.vector"), 15);
        dropdown(23831, body, {0, 28, controls, 31}, {tr("finish.keep"), tr("finish.binary"), tr("finish.smooth")},
                 std::size_t(style.vectors), [&style, redraw](auto n) {
                     style.vectors = VectorMode(n);
                     redraw();
                 });
        auto level = [&](Id id, float top, unsigned& amount) {
            label(id, body, {2, top, 90, 30}, tr("finish.width") + "  " + std::to_string(amount), 12);
            slider(id + 1, body, {96, top, controls - 96, 30}, 0, 255, amount, [this, id, &amount](double v) {
                const auto value = unsigned(std::lround(v));
                if (value == amount)
                    return;
                amount = value;
                scene().set_text(id, tr("finish.width") + "  " + std::to_string(amount));
                // Coalesce fast drag packets. Let a running pass finish so
                // a slow drawing can still update while the slider is held.
                finishing.preview_pending = true;
            });
        };
        if (style.vectors == VectorMode::Binary)
            level(23832, 63, style.vector_level);
        else if (style.vectors == VectorMode::Vector) {
            toggle(23832, {0, 63, half_control, 32}, tr("finish.join"), style.join,
                   [&style] { style.join = !style.join; });
            if (style.join) {
                field(23833, {half_control + 8, 63, half_control - 38, 32}, d.gap, tr("finish.gap"),
                      [this](auto text) { finishing.gap = text; });
                label(23834, body, {controls - 26, 63, 26, 32}, "mm", 12);
            }
        }
        label(23835, body, {1, 106, controls, 25}, tr("finish.raster"), 15);
        dropdown(23836, body, {0, 133, controls, 31}, {tr("finish.binary"), tr("finish.smooth")}, !style.binary_raster,
                 [&style, redraw](auto n) {
                     style.binary_raster = !n;
                     redraw();
                 });
        if (style.binary_raster)
            level(23837, 168, style.raster_level);
        label(23839, body, {1, 207, controls, 25}, tr("finish.layers"), 15);
        constexpr std::array choices{Category::Draft,       Category::RasterNormal, Category::Modify,
                                     Category::Text,        Category::Shadow,       Category::Indicate,
                                     Category::CameraFrame, Category::Select,       Category::VanishingPoint};
        constexpr std::array captions{"finish.draft", "finish.normal",    "finish.correct",
                                      "finish.text",  "finish.shadow",    "finish.indicate",
                                      "finish.frame", "finish.selection", "finish.vanishing"};
        for (unsigned i = 0; i < choices.size(); ++i) {
            auto& check = style.include[std::size_t(choices[i])];
            toggle(23840 + i, {(i % 2) * (half_control + 8), 239 + 33.f * (i / 2), half_control, 30}, tr(captions[i]),
                   check, [&check] { check = !check; });
        }
        toggle(23850, {0, 414, controls, 30}, tr("finish.recolor"), style.change_main,
               [&style] { style.change_main = !style.change_main; });
        if (style.change_main) {
            field(23851, {0, 448, half_control, 32}, d.color, tr("layers.hex"),
                  [this](auto text) { finishing.color = text; });
            button(23852, body, {half_control + 8, 448, half_control, 32}, tr("finish.current_ink"), [this, redraw] {
                auto value = options.color;
                auto rgb = unsigned(((value >> 8) & 255) << 16 | ((value >> 24) & 255) << 8 | ((value >> 40) & 255));
                finishing.color = color_text(rgb);
                redraw();
            });
        }
        auto left = stack ? 0.f : controls + 20;
        auto top = stack ? 494.f : 0.f;
        auto total = width - left;
        auto segment = (total - 10) / 2;
        const bool two_rows = total < 430;
        float height = stack ? std::max(190.f, segment * .94f) : std::max(183.f, viewport - (two_rows ? 123 : 86));
        for (int i = 0; i < 2; ++i) {
            auto x = left + i * (segment + 10);
            label(23856 + i, body, {x, top, segment, 26}, tr(i ? "finish.after" : "finish.before"), 14,
                  ui::Align::Center);
            Widget picture{Id(23858 + i), body, Kind::Canvas, {x, top + 31, segment, height}};
            picture.accepts_trackpad = true;
            picture.accessible_name = tr(i ? "finish.after" : "finish.before");
            picture.paint = [this, i](auto& p, Rect box) {
                const auto& page = finish_pictures[i];
                auto colors = ui::palette(scene().theme());
                p.box(box, colors.background, 9);
                if (!page) {
                    p.text(box, finishing.error.empty() ? tr("finish.preparing") : finishing.error, colors.secondary,
                           13, ui::Align::Center);
                    return;
                }
                const auto& image = page->levels.front();
                auto target = fit(box, float(image->width), float(image->height));
                target.x += finish_pan.x - (finish_zoom - 1) * target.w * .5f;
                target.y += finish_pan.y - (finish_zoom - 1) * target.h * .5f;
                target.w *= finish_zoom;
                target.h *= finish_zoom;
                const auto scale = target.w * p.scale() / image->width;
                auto clip = p.clipped(box);
                clip.box(target, ui::Color::rgb(0xffffff));
                clip.image(target, page->at_scale(scale), 1, scale >= 1 ? ui::Sampling::Nearest : ui::Sampling::Linear);
                const auto& detail = finishing.detail[i];
                if (detail.image && detail.region.vectors == page->vectors) {
                    const auto& area = detail.region.area;
                    const float step = target.w / image->width;
                    clip.image(
                        {target.x + area.x * step, target.y + area.y * step, area.width * step, area.height * step},
                        detail.image, 1, ui::Sampling::Linear);
                }
            };
            picture.on_event = [this, anchor = std::make_shared<ui::Point>()](auto& s, auto id, const auto& event) {
                using enum ui::Input;
                if (event.type == Down) {
                    s.claim_drag();
                    if (event.clicks >= 2)
                        set_finish_view(1, {});
                    *anchor = {event.position.x - finish_pan.x, event.position.y - finish_pan.y};
                } else if (event.type == Move && s.captured() == id)
                    set_finish_view(finish_zoom, {event.position.x - anchor->x, event.position.y - anchor->y});
                else if (event.type == Wheel || event.type == Magnify)
                    zoom_finish(s.bounds(id), event.type == Magnify ? event.wheel.y : std::exp(event.wheel.y * .1),
                                event.position, event.position, finish_zoom, finish_pan);
                else if (event.type == Pan)
                    set_finish_view(finish_zoom, {finish_pan.x + event.wheel.x, finish_pan.y + event.wheel.y});
                else if (event.type == SmartMagnify)
                    set_finish_view(1, {});
            };
            put(std::move(picture));
        }
        const auto row = top + height + 39;
        const float zoom_width = two_rows ? total : std::clamp(total * .50f, 268.f, 420.f);
        const float zx = left + total - zoom_width, zy = row + (two_rows ? 38 : 0);
        std::vector<DrawingId> ids;
        std::vector<std::string> files;
        for (auto& item : project.drawings())
            if (finish::category(item) == d.group) {
                ids.push_back(item.id);
                files.push_back(item.name);
            }
        const auto selected = std::ranges::find(ids, d.sample) - ids.begin();
        dropdown(23860, body, {left, row, two_rows ? total : total - zoom_width - 8, 32}, files, selected,
                 [this, ids, redraw](auto i) {
                     finishing.sample = ids.at(i);
                     finishing.source.reset();
                     finishing.pinch.reset();
                     finish_pictures = {};
                     finish_pan = {};
                     redraw();
                 });
        button(23861, body, {zx, zy, 32, 32}, "−",
               [this] { set_finish_view(finish_zoom * .5, {finish_pan.x * .5f, finish_pan.y * .5f}); });
        slider(23862, body, {zx + 36, zy, zoom_width - 174, 32}, -1, 5, std::log2(finish_zoom),
               [this](double exponent) {
                   auto zoom = std::exp2(exponent);
                   auto factor = float(zoom / finish_zoom);
                   set_finish_view(zoom, {finish_pan.x * factor, finish_pan.y * factor});
               });
        button(23863, body, {left + total - 134, zy, 32, 32}, "+", [this] {
            if (finish_zoom < 32) {
                const float factor = float(std::min(2., 32. / finish_zoom));
                set_finish_view(finish_zoom * factor, {finish_pan.x * factor, finish_pan.y * factor});
            }
        });
        label(23864, body, {left + total - 100, zy, 64, 32}, std::to_string(std::lround(finish_zoom * 100)) + "%", 13,
              ui::Align::Center);
        icon(23865, body, {left + total - 32, zy, 32, 32}, Glyph::Fit, tr("key_manager.fit_to_window"),
             [this] { set_finish_view(1, {}); });
        extent = std::max(488.f, zy + 40);
    }
    scene().set_vertical_scroll(body, std::max(viewport, extent), d.scroll);
    auto note = !d.error.empty() ? d.error : tr(details ? "finish.preview_hint" : "finish.hint");
    label(23869, Dlg, {17, h - 67, w - 34, 23}, note, 12);
    button(23870, Dlg, {w - 226, h - 40, 94, 32}, tr("settings.close"), [this] { dismiss_settings(); });
    button(
        23871, Dlg, {w - 124, h - 40, 106, 32}, tr(details ? "key_manager.ok" : "finish.start"),
        [this, leave] {
            if (finishing.details) {
                if (validate(finishing)) {
                    finishing.previous = finishing.draft.style[std::size_t(finishing.group)];
                    finishing.scroll = 0;
                    leave();
                } else
                    rebuild = true;
            } else
                start_finish();
        },
        true, !dialog);
}
}  // namespace retas::studio
