#include "app.hpp"
#include "media_links.hpp"
#include "rgb_hex.hpp"
#include "../project/labels.hpp"
#include "../project/cut_io.hpp"
#ifdef __ANDROID__
#include "../../platform/android.hpp"
#endif
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <sstream>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
using enum CutPage;
fs::path local_parent(bool delivery) {
#ifdef RETAS_MOBILE
    auto* home = std::getenv("HOME");
    if (!home || !*home)
        throw std::runtime_error(tr("cut.storage"));
    auto dir = fs::path(home) / "Documents" / (delivery ? "Exports" : "Cuts");
    fs::create_directories(dir);
    return dir;
#else
    (void)delivery;
    return {};
#endif
}
int count_value(std::string_view text, bool allow_zero = false) {
    int value{};
    auto [p, err] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (err != std::errc{} || p != text.data() + text.size() || value < (allow_zero ? 0 : 1))
        throw std::invalid_argument(tr(allow_zero ? "xsheet.nonnegative" : "dialogs.enter_a_positive_integer"));
    return value;
}
fs::path project_name(std::string_view value) {
    auto name = cut_io::component(value);
    if (!cut_io::project_archive(name))
        name += ".star";
    return name;
}
std::string suggested(const fs::path& dir, const std::string& base) {
    auto value = base;
    if (!dir.empty()) {
        for (std::size_t i = 2; fs::exists(dir / cut_io::component(value)) || fs::exists(dir / project_name(value));
             ++i)
            value = base + "-" + std::to_string(i);
    }
    return value;
}
std::string bank_label(ScoreBank bank) {
    return tr(bank == ScoreBank::Primary ? "inspector.key_animation" : "inspector.inbetween");
}
fs::path clip_name(std::string_view value, bool spider = false) {
    auto name = cut_io::component(value);
    const auto suffix = spider ? ".spider" : ".clip";
    if (ascii_lower(utf8(name.extension())) != suffix)
        name += suffix;
    return name;
}
std::string suggested_clip(const fs::path& dir, const std::string& base, bool spider = false) {
    if (dir.empty())
        return base;
    auto stem = utf8(clip_name(base, spider).stem());
    auto name = stem;
    for (std::size_t n = 2; fs::exists(fs::symlink_status(dir / clip_name(name, spider))); ++n)
        name = stem + "-" + std::to_string(n);
    return name;
}
}  // namespace
int CutWindow::duration_frames() const {
    if (!seconds_frames)
        return count_value(fields[7]);
    auto component = [](std::string_view text) {
        unsigned value{};
        auto [p, err] = std::from_chars(text.data(), text.data() + text.size(), value);
        if (err != std::errc{} || p != text.data() + text.size() || value > score_max_frames)
            throw std::invalid_argument(tr("cut.range"));
        return value;
    };
    const auto frames = std::uint64_t(component(fields[11])) * count_value(fields[6]) + component(fields[12]);
    if (frames > score_max_frames || !frames)
        throw std::invalid_argument(tr("cut.range"));
    return int(frames);
}
std::string CutWindow::duration_summary() const {
    try {
        const int frames = duration_frames(), fps = count_value(fields[6]);
        if (frames > score_max_frames || fps > UINT16_MAX)
            return "—";
        return seconds_frames ? std::to_string(frames) + " " + tr("cut.frameUnit")
                              : std::to_string(frames / fps) + " " + tr("cut.seconds") + " + " +
                                    std::to_string(frames % fps) + " " + tr("cut.frameUnit");
    } catch (const std::invalid_argument&) {
        return "—";
    }
}
CutSpec CutWindow::creation_spec(std::shared_ptr<const CutStructure> layout) const {
    auto v = [this](int i) { return i == 7 ? duration_frames() : count_value(fields[i], i == 9); };
    const int fps = v(6);
    const auto count =
        layout ? int(std::ranges::count(layout->stage.nodes, StageKind::Artwork, &StageNode::kind)) : v(8);
    if (fps > UINT16_MAX || v(7) > score_max_frames || v(7) < 4 || !count || count > score_max_layers)
        throw std::invalid_argument(tr("cut.range"));
    if (std::int64_t(v(9) - 1) * v(10) >= v(7))
        throw std::invalid_argument(tr("cut.too_short"));
    double dpi{};
    std::istringstream value(fields[5]);
    value.imbue(std::locale::classic());
    if (!(value >> dpi) || !value.eof() || !(dpi > 0 && dpi <= 12000))
        throw std::invalid_argument(tr("cut.range"));
    CutSpec spec{fields[0], fields[1], fields[2],          v(3), v(4),  count, v(7), v(9),
                 v(10),     dpi,       std::uint16_t(fps), bank, vector};
    spec.structure = std::move(layout);
    if (spec.structure && preset)
        spec.paper = preset->paper;
    if (frames_on_paper) {
        spec.frames_on_paper = frames_on_paper;
        auto& paper = *spec.frames_on_paper;
        if (std::lround(paper.width) != spec.width)
            paper.width = spec.width;
        if (std::lround(paper.height) != spec.height)
            paper.height = spec.height;
        if (!paper.valid() || paper.paper_width() > 20000 || paper.paper_height() > 20000)
            throw std::invalid_argument("animationPaper.invalid");
        spec.width = int(std::lround(paper.paper_width()));
        spec.height = int(std::lround(paper.paper_height()));
    }
    return spec;
}
void App::cut_page(CutPage page) {
    if (dialog || opening.valid() || gesture || helper_drag || xview.adding.valid())
        return;
    const bool layer_edit = page == Layer || page == Plane || page == NewLayer || page == NewPlane;
    if (page != None && page != Menu && page != Create &&
        (cut.job.valid() || (layer_edit ? writing_files() : writing()))) {
        message(tr("app.wait_for_background_saves_to_finish"));
        return;
    }
    close_popup_panel();
    cut.page = page;
    cut.films = {};
    cut.preset.reset();
    cut.error.clear();
    cut.locals.clear();
    cut.selected = 0;
    cut.bank = bank;
    cut.vector = !project.active_id() || project.active().document->data.dga;
    cut.fields = {};
    cut.seconds_frames = false;
    cut.creating_frames = false;
    cut.frame_edit.reset();
    cut.frames_on_paper.reset();
    if (page == PaperFrames)
        cut.frames_on_paper = project.animation_paper();
    cut.local = false;
    cut.parent.clear();
    cut.missing = 0;
    rebuild = true;
    if (page == None)
        return;
    if (page == Convert || page == Revert || page == Type) {
        if (!project.editable()) {
            cut.page = None;
            return;
        }
        cut.drawing = project.key(project.active_id());
        cut.edit_text = cut.line = false;
        cut.text_layout = {};
        cut.use_ink = true;
        return;
    }
    if (page == NewLayer || page == NewPlane || page == Layer || page == Plane) {
        if (!project.editable() || project.active().document->data.current_layer < 0) {
            cut.page = None;
            return;
        }
        auto& d = project.active().document->data;
        auto index = std::size_t(d.current_layer);
        if (index >= d.layers.size()) {
            cut.page = None;
            return;
        }
        cut.vector = d.dga;
        if (page == NewLayer) {
            cut.correction_paper = true;
            cut.layer_family = d.dga ? 0x22100000u : 0x10000100u;
            cut.trace_colors = preferences_.default_planes;
            cut.trace_palette = preferences_.trace_palette;
            cut.trace_hex = rgb_hex::hex(ink_colors[ink_index]);
            cut.trace_selected = cut.trace_colors.size();
            cut.trace_scroll = 0;
            cut.fields[0] = tr("palettes.layer") + std::to_string(d.layers.size() + 1);
        }
        auto read_name = [this](const Bytes& value) {
            // Presentation labels (type, pitch and bit depth) never enter the DGA name field.
            cut.original_name.clear();
            try {
                cut.original_name = decode_native_preference_text(value, project.encoding());
            } catch (const std::exception&) {
                // Retain undecodable original bytes unless the user supplies a new name.
            }
            cut.fields[0] = cut.original_name;
        };
        if (page == NewPlane) {
            if (!can_add_plane(*project.active().document)) {
                cut.page = None;
                return;
            }
            begin_plane(d.layers.at(index));
        }
        if (page == Layer) {
            const auto& style = d.layers.at(index).common;
            cut.plane_color = cut.original_color = style.color;
            cut.correction_paper = bool(style.flags[4]) && bool(style.color >> 48);
            cut.plane_hue = hue;
            cut.color_page = 0;
            read_name(d.layers.at(index).common.name);
            cut.fields[1] = std::to_string(d.layers.at(index).common.opacity);
        }
        if (page == Plane) {
            cut.vector = false;
            if (!d.active_plane()) {
                cut.page = None;
                return;
            }
            cut.plane_color = cut.original_color = d.active_plane()->common.color;
            cut.color_page = 0;
            cut.plane_hue = hue;
            read_name(d.active_plane()->common.name);
        }
        return;
    }
    if (page == Single) {
        auto presets = std::move(cut.paper.saved);
        cut.paper = {};
        cut.paper.saved = std::move(presets);
        const auto file = PaperForm::path(opts.settings);
        if (!file.empty() && fs::exists(file)) {
            try {
                cut.paper.saved = PaperForm::read(file);
            } catch (const std::exception&) {
                cut.error = tr("paper.bad_preset");
            }
        }
        cut.parent = local_parent(false);
        cut.local = !cut.parent.empty();
        if (!cut.local && !project.source_path().empty())
            cut.parent = project.source_path().parent_path();
        cut.fields[0] = suggested_clip(cut.parent, tr("cut.untitled"));
        cut.fields[3] = "1920";
        cut.fields[4] = "1080";
        cut.fields[5] = "144";
    } else if (page == CutPage::Timeline) {
        cut.copy_exposures = false;
        if (!project.sheet())
            cut.bank = ScoreBank::Derived;
        auto next = project.timeline_count() + 1;
        for (;;) {
            cut.fields[0] = tr("timing.page") + " " + std::to_string(next++);
            bool duplicate = false;
            for (std::size_t i = 0; i < project.timeline_count(); ++i)
                duplicate |= cut.fields[0] == project.timeline_info(i).name;
            if (!duplicate)
                break;
        }
        cut.fields[6] = project.sheet() ? std::to_string(project.sheet()->data().general.fps) : "24";
        cut.fields[7] = project.sheet() ? std::to_string(project.sheet()->data().general.frame_count) : "24";
    } else if (page == ClipSave || page == ClipExport || page == SpiderSave) {
        cut.parent = local_parent(page == ClipExport || (page == SpiderSave && !project.can_attach_spider()));
        cut.local = !cut.parent.empty();
        if (cut.parent.empty() && !project.source_path().empty())
            cut.parent = project.source_path().parent_path();
        if (cut.parent.empty() && page == SpiderSave && !project.import_origin().empty())
            cut.parent = project.import_origin().parent_path();
        auto base = page == SpiderSave && project.active_id() ? utf8(path_of(project.active().name).stem())
                                                              : project.cut_name();
        if (base.empty() && project.active_id())
            base = utf8(path_of(project.active().name).stem());
        if (base.empty())
            base = "Drawing";
        cut.fields[0] = suggested_clip(cut.parent, base, page == SpiderSave);
    } else if (page == Create) {
        cut.preset = std::make_shared<CutPresetForm>();
        cut.preset->saved = cut_presets::list(opts.settings);
        cut.films.format = 1;
        cut.parent = local_parent(false);
        cut.local = !cut.parent.empty();
        if (!cut.local && project.working_cut())
            cut.parent = project.packed() ? project.source_path().parent_path() : project.root().parent_path();
        cut.fields = {suggested(cut.parent, "C-001-0001"),
                      "1",
                      "1",
                      "1920",
                      "1080",
                      "144",
                      "24",
                      "24",
                      std::to_string(CutWindow::last_tracks(opts.settings)),
                      "1",
                      "2"};
        cut.bank = ScoreBank::Derived;
    } else if (page == Add) {
        if (!project.sheet()) {
            cut.page = Menu;
            return;
        }
        if (!project.drawing_base()) {
            cut.page = None;
            if (!xview.open)
                toggle_sheet();
            sheet_fill(FillMode::Drawings);
            return;
        }
        auto current = held_label(project.sheet()->data(), bank, track, frame, project.encoding());
        auto layer =
            decode_native_preference_text(layers(project.sheet()->data(), bank)[track].name, project.encoding());
        unsigned n = 0;
        for (auto& item : project.drawings())
            if (!item.pinned && (!item.bank || item.bank == bank) && item.track == layer)
                n = std::max(n, drawing_number(item.number).value_or(0));
        cut.fields[0] = (current && project.blank()) ? *current : std::to_string(n + 1);
        cut.fields[1] = std::to_string(frame + 1);
    } else if (page == Save || page == Export) {
        cut.films.collect(project);
        cut.parent = local_parent(page == Export);
        cut.local = !cut.parent.empty();
        std::string name = project.cut_name().empty() ? "C-001-0001" : project.cut_name();
        if (page == Save && !project.source_path().empty())
            name += "-copy";
        if (page == Export && !project.root().empty() && cut.parent.empty())
            name += "-export";
        cut.fields[0] = suggested(cut.parent, name);
        cut.missing = project.exposure_report().missing.size();
    } else if (page == Local) {
        for (bool out : {false, true}) {
            auto dir = local_parent(out);
            if (dir.empty())
                continue;
            for (auto& item : fs::directory_iterator(dir)) {
                if (!item.is_symlink() && item.is_regular_file() &&
                    (cut_io::project_archive(item.path()) || ascii_lower(utf8(item.path().extension())) == ".clip" ||
                     ascii_lower(utf8(item.path().extension())) == ".spider")) {
                    cut.locals.push_back(item.path());
                    continue;
                }
                if (!item.is_directory() || item.is_symlink() || utf8(item.path().filename()).starts_with('.'))
                    continue;
                auto base = item.path() / item.path().filename();
                base += ".sxf";
                if (fs::is_regular_file(base))
                    cut.locals.push_back(item.path());
            }
        }
#ifdef __ANDROID__
        // Each document provider import has its own directory, even when
        // multiple providers use the same display name.
        auto imports = local_parent(false).parent_path() / "Imports";
        if (fs::is_directory(fs::symlink_status(imports)))
            for (const auto& dir : fs::directory_iterator(imports)) {
                if (!fs::is_directory(dir.symlink_status()))
                    continue;
                for (const auto& file : fs::directory_iterator(dir))
                    if (fs::is_regular_file(file.symlink_status()) &&
                        (cut_io::project_archive(file.path()) ||
                         ascii_lower(utf8(file.path().extension())) == ".clip" ||
                         ascii_lower(utf8(file.path().extension())) == ".spider"))
                        cut.locals.push_back(file.path());
            }
#endif
        std::ranges::sort(cut.locals);
    }
}
void App::choose_cut_parent() {
    if (dialog)
        return;
    dialog = true;
    window->open_folder([this](std::string path) {
        dialog = false;
        if (path.empty())
            return;
        try {
            cut.parent = path_of(path);
            cut.error.clear();
            cut.local = false;
            if (cut.page == ClipSave || cut.page == ClipExport || cut.page == SpiderSave ||
                (cut.page == Single && cut.fields[0] == tr("cut.untitled")) ||
                (cut.page == Export && cut.films.format == FilmPicker::clip_format))
                cut.fields[0] = suggested_clip(cut.parent, cut.fields[0],
                                               cut.page == SpiderSave || cut.films.format == FilmPicker::spider_format);
            else if (cut.page != Create && cut.page != Single)
                cut.fields[0] = suggested(cut.parent, cut.fields[0]);
        } catch (const std::exception& e) {
            cut.error = tr(e.what());
        }
        rebuild = true;
    });
}
void App::save_spider(const fs::path& file, bool replace) {
    if (cut.job.valid() || writing() || dialog || opening.valid() || gesture || helper_drag || xview.adding.valid())
        return;
    const bool working = project.can_attach_spider();
    cut.job = project.publish_spider(file, working, stored_profile(), replace, false, spider_thumbnail());
    cut.spider_job = true;
    cut.saving_original =
        working && project.spider_file() && fs::absolute(file).lexically_normal() == project.source_path();
    cut.work_save = working;
    cut.page = None;
    rebuild = true;
    message(tr("cut.writing"));
}
void App::save_clip(const fs::path& file, bool working, bool replace) {
    if (cut.job.valid() || writing() || dialog || opening.valid() || gesture || helper_drag || xview.adding.valid())
        return;
    project.remember_timeline(bank, track, frame);
    cut.job = project.publish_clip(file, bank, working, stored_profile(), replace);
    cut.clip_job = true;
    cut.saving_original =
        working && project.clip_file() && fs::absolute(file).lexically_normal() == project.source_path();
    cut.work_save = working;
    cut.page = None;
    rebuild = true;
    message(tr("cut.writing"));
}
void App::publish_cut() {
    if (cut.job.valid() || writing() || dialog || opening.valid())
        return;
    if (cut.parent.empty()) {
        choose_cut_parent();
        return;
    }
    if (cut.page == SpiderSave) {
        save_spider(cut.parent / clip_name(cut.fields[0], true));
        return;
    }
    if (cut.page == ClipSave || cut.page == ClipExport ||
        (cut.page == Export && cut.films.format == FilmPicker::clip_format)) {
        save_clip(cut.parent / clip_name(cut.fields[0]), cut.page == ClipSave);
        return;
    }
    auto name = cut_io::component(cut.fields[0]);
    if (cut.page == Save)
        name = project_name(cut.fields[0]);
    else if (cut.films.format) {
        if (cut_io::project_archive(name))
            name.replace_extension();
        name += cut.films.format == 1 ? ".star" : ".zip";
    }
    const auto path = cut.parent / name;
    if (fs::symlink_status(path).type() != fs::file_type::not_found)
        throw std::invalid_argument(tr("cut.exists"));
    const auto& filter = cut.films.selection;
    cut.work_save = !filter && cut.page == Save && project.root().empty() && project.sheet_path().empty();
    std::vector<fs::path> names;
    if (cut.page == Export && !cut.films.names.empty())
        names = cut.films.names.resolve(project.export_paths(filter ? &*filter : nullptr), project.encoding());
    if (filter)
        cut.job =
            project.export_tracks(path, cut.bank, *filter, preferences_.saved_minimum_width, stored_profile(), names);
    else
        cut.job = project.publish_cut(path, cut.bank, cut.work_save, preferences_.saved_minimum_width, stored_profile(),
                                      names);
    cut.page = None;
    rebuild = true;
    message(tr("cut.writing"));
}
void App::finish_publish() {
    using namespace std::chrono_literals;
    if (cut.job.valid() && cut.job.wait_for(0ms) == std::future_status::ready) {
        const bool clip_job = std::exchange(cut.clip_job, false);
        const bool spider_job = std::exchange(cut.spider_job, false);
        const bool original = std::exchange(cut.saving_original, false);
        const bool backup = std::exchange(cut.local_backup, false);
        try {
            auto result = cut.job.get();
            if (clip_job && project.source_path() != result.project_file) {
                try {
                    carry_media_access(opts.settings, project.source_path(), result.project_file, project.media());
                } catch (const std::exception&) {
                    message(tr("media.accessError"));
                }
            }
            if (backup) {
                home.remember({result.project_file, utf8(result.project_file.stem())});
                recovery = Recovery::Local;
                message(tr("save.backedUp") + utf8(result.project_file));
                rebuild = true;
                return;
            }
            if (result.working || result.package) {
                if (result.working)
                    home.session = true;
                else if (!result.project_file.empty() && opts.capture.empty())
                    home.remember({result.project_file, utf8(result.project_file.stem())});
            }
            cut.completed = result.project_file;
            cut.missing = result.missing_labels;
            if (result.working) {
                project.finish_cut(std::move(result));
                if (!project.modified())
                    clear_write_error();
                saved_artwork(*this, cut.completed);
                remember_recent(true);
                if (project.active_id())
                    refresh();
                message((project.modified() ? tr("app.saved_there_are_more_recent_changes") : tr("cut.saved")) +
                        utf8(cut.completed.filename()));
            } else {
                if ((!scene().modal() || scene().contains(15901)) && !cut.visible() && !dialog && !motion)
                    cut.page = Complete;
                message(tr("cut.delivered") + utf8(cut.completed.filename()));
            }
        } catch (const std::exception& e) {
            cut.save_again = false;
            if (backup) {
                recovery = Recovery::Pending;
                message(tr("session.local_fallback") + tr(e.what()));
                rebuild = true;
                return;
            }
            if (cut.work_save && (original || (!clip_job && project.packed()))) {
                fail_saves(e, write_destination());
                cut.page = None;
                rebuild = true;
                message(last_notice);
                return;
            }
            cut.error = tr(e.what());
            if ((!scene().modal() || scene().contains(15901)) && !cut.visible() && !dialog && !motion)
                cut.page = spider_job ? SpiderSave
                           : clip_job ? (cut.work_save ? ClipSave : ClipExport)
                                      : (cut.work_save ? Save : Export);
            message(tr("cut.failed") + cut.error);
        }
        rebuild = true;
    }
    if (cut.save_again && !xview.adding.valid() && !cut.job.valid() && !writing() && !gesture && !helper_drag &&
        !dialog && !opening.valid()) {
        cut.save_again = false;
        try {
            save_all();
        } catch (const std::exception& e) {
            message(tr(e.what()));
        }
    }
}
void App::close_cut() {
    if (writing() || cut.job.valid() || exporting.valid() || opening.valid()) {
        message(tr("cut.writing"));
        return;
    }
    close_session();
}
void App::cut_dialog(Box viewport) {
    if (cut.page == Create && cut.preset && (cut.preset->draft || cut.preset->busy)) {
        cut_preset_panel(viewport);
        return;
    }
    if (cut.page == PaperFrames) {
        animation_paper_dialog(viewport);
        return;
    }
    if (cut.page == LightTint) {
        light_tint_dialog(viewport);
        return;
    }
    if (cut.films.open && (cut.page == Save || cut.page == Export)) {
        film_picker(viewport);
        return;
    }
    if (cut.page == Revert || cut.page == Convert || cut.page == Type) {
        paper_action_dialog(viewport);
        return;
    }
    if (cut.page == NewLayer || cut.page == NewPlane || cut.page == Layer || cut.page == Plane) {
        layer_dialog(viewport);
        return;
    }
    const auto page = cut.page;
    if (!liquid.walls.empty())
        viewport = viewport.clipped(liquid.walls);
    const auto w = std::min(viewport.w - 20, page == Single ? 620.f : 556.f);
    const float desired = page == Create              ? 644
                          : page == Menu              ? 612
                          : page == Single            ? (cut.films.format ? 766 : 718)
                          : page == CutPage::Timeline ? 335
                          : page == ClipSave || page == ClipExport || page == SpiderSave ? 344
                          : page == Export                                               ? 493
                          : page == Save                                                 ? 355
                          : page == Add                                                  ? 297
                                                                                         : 254;
    const auto h = std::min(viewport.h - 24, desired);
    const float top = viewport.y + (viewport.h - h) *
#ifdef RETAS_MOBILE
                                       .25f;
#else
                                       .5f;
#endif
    auto close = [this] {
        cut.page = None;
        cut.error.clear();
        rebuild = true;
    };
    Widget shell{Dlg, 0, Kind::Modal, {viewport.x + (viewport.w - w) / 2, top, w, h}, 50};
    shell.translucent = preferences_.placement != GlassPlacement::Off;
    shell.radius = 20;
    shell.on_event = [close](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Dismiss)
            close();
    };
    put(shell);
    const auto title = page == Create              ? "cut.new"
                       : page == Single            ? "cut.single"
                       : page == CutPage::Timeline ? (project.clip_file() ? "timing.addClip" : "timing.newPage")
                       : page == SpiderSave        ? (project.can_attach_spider() ? "spider.saveAs" : "spider.export")
                       : page == ClipSave          ? "clip.saveAs"
                       : page == ClipExport        ? "clip.export"
                       : page == Add               ? "cut.add"
                       : page == Export            ? "cut.export"
                       : page == Save              ? "star.save_as"
                       : page == Close             ? "liquid.leave"
                       : page == ClearRecording    ? "record.clear"
                       : page == Local             ? "cut.local"
                       : page == Complete          ? "cut.finished"
                                                   : "cut.project";
    label(15901, Dlg, {21, 10, w - 80, 38}, tr(title), 20);
    icon(15902, Dlg, {w - 51, 11, 34, 34}, Glyph::Close, tr("dialogs.cancel"), close, false, true, 17);
    const Id body = 15903;
    put({body, Dlg, Kind::Group, {17, 54, w - 26, h - 109}});
    const auto inner = w - 40, half = (inner - 12) / 2;
    const float bottom = h - 49;
    auto field = [&](unsigned index, float x, float y, float width, float caption, std::string label_text) {
        label(15920 + index, body, {x, y, caption - 4, 34}, std::move(label_text), 13);
        Widget input{15940 + index, body, Kind::TextField, {x + caption, y, width - caption, 35}, 0, cut.fields[index]};
        input.accessible_name = scene().get(15920 + index).text;
        input.on_event = [this, index](auto& s, auto id, const auto& e) {
            if (e.type == ui::Input::Change) {
                cut.fields[index] = s.get(id).text;
                if ((index == 6 || index == 7 || index > 10) && s.contains(15954))
                    s.set_text(15954, cut.duration_summary());
                if (cut.page == Create ||
                    (!index && (cut.page == ClipSave || cut.page == ClipExport || cut.page == SpiderSave))) {
                    cut.error.clear();
                    if (s.contains(15905))
                        s.set_text(15905, {});
                }
                if (!index && cut.page == Single) {
                    const auto name = ascii_lower(cut.fields[index]);
                    if (name.ends_with(".spider")) {
                        cut.films.format = FilmPicker::spider_format;
                        rebuild = true;
                    } else if (name.ends_with(".clip")) {
                        cut.films.format = FilmPicker::clip_format;
                        rebuild = true;
                    } else if (name.ends_with(".dga") || name.ends_with(".cel")) {
                        cut.films.format = 0;
                        cut.vector = name.ends_with(".dga");
                        rebuild = true;
                    }
                } else if (!index && (cut.page == Export || cut.page == Create)) {
                    const auto name = ascii_lower(cut.fields[index]);
                    const std::size_t type = name.ends_with(".star")                           ? 1
                                             : name.ends_with(".zip")                          ? 2
                                             : name.ends_with(".clip") && !cut.films.selection ? FilmPicker::clip_format
                                                                                               : 0;
                    if (type && type != cut.films.format) {
                        cut.films.format = type;
                        rebuild = true;
                    }
                }
            }
            if (e.type == ui::Input::KeyDown && e.key == ui::Key::Return)
                s.focus(0);
        };
        put(input);
    };
    auto confirm = [&](std::string label, std::function<void()> action, bool enabled = true) {
        button(
            15904, Dlg, {w - 164, bottom, 144, 36}, std::move(label),
            [this, action] {
                try {
                    action();
                } catch (const std::exception& e) {
                    cut.error = tr(e.what());
                    if (scene().contains(15905))
                        scene().set_text(15905, cut.error);
                    message(cut.error);
                }
            },
            true, enabled);
    };
    label(15905, Dlg, {17, bottom, w - 190, 35}, cut.error, 12);
    auto duration = [&](float y) {
        const auto mode = std::min(128.f, inner * .31f);
        const auto end = std::min(131.f, inner * .25f);
        const auto gap = 8.f;
        const auto cell = (inner - mode - end - 3 * gap) / 2;
        dropdown(15953, body, {0, y, mode, 35}, {tr("cut.frames"), tr("cut.secondsFrames")}, cut.seconds_frames,
                 [this](auto n) {
                     if (bool(n) == cut.seconds_frames)
                         return;
                     try {
                         const auto count = cut.duration_frames(), fps = count_value(cut.fields[6]);
                         cut.fields[7] = std::to_string(count);
                         cut.fields[11] = std::to_string(count / fps);
                         cut.fields[12] = std::to_string(count % fps);
                         cut.seconds_frames = bool(n);
                         cut.error.clear();
                     } catch (const std::invalid_argument& ex) {
                         cut.error = ex.what();
                     }
                     rebuild = true;
                 });
        if (cut.seconds_frames) {
            field(11, mode + gap, y, cell, std::min(38.f, cell * .38f), tr("cut.seconds"));
            field(12, mode + 2 * gap + cell, y, cell, std::min(38.f, cell * .38f), tr("cut.frameUnit"));
        } else
            field(7, mode + gap, y, cell * 2 + gap, 5, "");
        label(15954, body, {inner - end, y, end, 35}, cut.duration_summary(), 12);
    };
    auto mode_picker = [&](float y) {
        if (page == Create && cut.films.format == FilmPicker::clip_format) {
            dropdown(15907, body, {0, y, half, 36}, {tr("layers.vector"), tr("layers.raster")}, !cut.vector,
                     [this](auto n) {
                         cut.vector = n == 0;
                         rebuild = true;
                     });
            return;
        }
        dropdown(15907, body, {0, y, half, 36}, {tr("dialogs.stylos_vector_dga"), tr("dialogs.paintman_raster_cel")},
                 !cut.vector, [this](auto n) { cut.vector = n == 0; });
    };
    auto bank_picker = [&](float y) {
        dropdown(15908, body, {half + 12, y, half, 36},
                 {bank_label(ScoreBank::Primary), bank_label(ScoreBank::Derived)}, cut.bank == ScoreBank::Derived,
                 [this](auto n) { cut.bank = n ? ScoreBank::Derived : ScoreBank::Primary; });
    };
    auto create_file = [this](CutSpec spec) {
        const bool as_clip = cut.films.format == FilmPicker::clip_format;
        const bool single = cut.page == Single;
        const bool as_spider = single && cut.films.format == FilmPicker::spider_format;
        auto name = cut_io::component(spec.name);
        if (cut_io::project_archive(name) || ascii_lower(utf8(name.extension())) == ".clip" ||
            ascii_lower(utf8(name.extension())) == ".spider")
            name.replace_extension();
        name = cut_io::component(utf8(name));
        spec.name = utf8(name);
        if (as_spider)
            name += ".spider";
        else if (as_clip)
            name += ".clip";
        else if (cut.films.format)
            name += cut.films.format == 2 ? ".zip" : ".star";
        if (cut.parent.empty()) {
            choose_cut_parent();
            return;
        }
        auto path = cut.parent / name;
        if (fs::symlink_status(path).type() != fs::file_type::not_found)
            throw std::invalid_argument(tr(as_spider ? "spider.exists" : as_clip ? "clip.exists" : "cut.exists"));
        opening =
            std::async(std::launch::async, [spec = std::move(spec), opts = opts.open, path = std::move(path),
                                            minimum = preferences_.saved_minimum_width, as_clip, as_spider, single] {
                auto project = single ? Project::create_single(spec, opts) : Project::create_cut(spec, opts);
                if (as_spider)
                    project.finish_cut(project.publish_spider(path, true).get());
                else if (as_clip)
                    project.finish_cut(project.publish_clip(path, spec.bank, true).get());
                else
                    project.finish_cut(project.publish_cut(path, spec.bank, true, minimum).get());
                return project;
            });
        cut.creating = std::exchange(cut.page, None);
        rebuild = true;
        message(tr("cut.creating"));
    };
    if (page == Menu) {
        const auto title = project.cut_name().empty() ? tr("cut.untitled") : project.cut_name();
        const auto total = project.drawings().size();
        label(15909, body, {2, 0, inner - 139, 25},
              title + (project.modified() ? "  •  " : "    ") + std::to_string(total) + tr("previews.drawings"), 14);
        button(
            15981, body, {inner - 136, 0, 136, 27}, tr("cut.example"),
            [this, close] {
                close();
                dispatch_shortcut("STUDIO_EXAMPLE");
            },
            false, !project.modified() && !project.light_modified() && !writing() && !cut.job.valid());
        float row = 32;
        auto line = [&](int id, std::string text, std::function<void()> action, bool enabled = true,
                        bool accent = false) {
            const auto y = row + (id / 2) * 40;
            button(
                id == 21 ? 15988 : 15960 + id, body, {(id % 2) * (half + 12), y, half, 36}, std::move(text),
                [this, close, action] {
                    close();
                    action();
                },
                accent, enabled);
        };
        const bool ready = !cut.job.valid() && !writing();
        line(0, tr("cut.new"), [this] { new_dialog(); });
        line(1, tr("key_manager.open_project"), [this] { pick_file(true); });
        line(2, tr("key_manager.open_file"), [this] { pick_file(false); });
#ifdef RETAS_MOBILE
        line(3, tr("cut.local"), [this] { cut_page(Local); }, ready);
#else
        line(3, tr("layout.save_drawing_as"), [this] { save(true); }, ready && project.editable());
#endif
        line(4, tr("cut.add"), [this] { cut_page(Add); }, project.sheet() && ready);
        line(
            5, tr(xview.open ? "xsheet.to_paper" : "xsheet.on_canvas"), [this] { toggle_sheet(); },
            project.has_sheet_view());
        line(6, tr("cut.save"), [this] { save_all(); }, ready);
        line(7, tr("cut.export"), [this] { cut_page(Export); }, project.sheet() && project.active_id() && ready, true);
        line(8, tr("inspector.export_xdts"), [this] { sheet_file(true); }, project.sheet() && ready);
        line(9, tr("key_manager.playback_settings"), [this] { open_motion_options(); }, project.sheet() && ready);
        line(10, tr("liquid.title"), [this] {
            liquid.settings = true;
            liquid.gesture_tab = true;
        });
        line(11, tr("liquid.leave"), [this] { cut_page(Close); }, ready);
        line(12, tr("star.save_as"), [this] { cut_page(Save); }, ready && project.sheet() && project.active_id());
        line(13, tr("movie.title"), [this] { open_movie(); }, project.sheet() && !opening.valid());
        line(14, tr("key_manager.export_finished_image"), [this] { open_finish(); }, !project.drawings().empty());
        line(15, tr("batch.lines"), [this] { open_batch(true); }, !project.drawings().empty());
        line(16, tr("cut.single"), [this] { cut_page(Single); }, ready);
        line(
            17, tr((project.clip_file() ? "timing.addClip" : "timing.newPage")),
            [this] { cut_page(CutPage::Timeline); }, ready && project.can_add_timeline() && !motion);
        line(18, tr("clip.saveAs"), [this] { cut_page(ClipSave); }, ready && project.active_id());
        line(19, tr("clip.export"), [this] { cut_page(ClipExport); }, ready && project.active_id());
        line(20, tr("picture.fromClipboard"), [this] { new_from_clipboard(); }, ready && !motion);
        line(
            21, tr(project.can_attach_spider() ? "spider.saveAs" : "spider.export"), [this] { cut_page(SpiderSave); },
            ready && project.active_id() && !project.blank());
        label(15989, body, {0, 474, inner, 21},
              project.clip_file() || project.spider_file() ? utf8(project.source_path())
              : project.root().empty()                     ? tr("cut.memory")
                                       : utf8(project.packed() ? project.source_path() : project.root()),
              12);
        confirm(tr("liquid.return"), close);
    } else if (page == Single) {
        const bool embedded = cut.films.format != 0;
        field(0, 0, 0, inner - 114, std::min(98.f, inner * .21f), tr("clip.fileName"));
        dropdown(15906, body, {inner - 105, 0, 105, 35}, {cut.vector ? ".dga" : ".cel", ".clip", ".spider"},
                 cut.films.format == FilmPicker::spider_format ? 2 : unsigned(embedded), [this](auto i) {
                     cut.films.format = i == 2 ? FilmPicker::spider_format : i ? FilmPicker::clip_format : 0;
                     cut.paper.preset = 0;
                     auto name = path_of(cut.fields[0]);
                     auto ext = ascii_lower(utf8(name.extension()));
                     if (ext == ".clip" || ext == ".spider" || ext == ".cel" || ext == ".dga")
                         cut.fields[0] = utf8(name.replace_extension());
                     rebuild = true;
                 });
        single_paper_controls(body, inner);
        label(15909, body, {0, 568, inner, 31}, tr("cut.singleHint"), 12);
        if (embedded) {
#ifdef __ANDROID__
            label(15912, body, {0, 608, inner, 36}, tr("cut.local_cuts"), 12);
#else
            button(15913, body, {0, 608, 134, 36}, tr("cut.destination"), [this] { choose_cut_parent(); });
            label(15912, body, {141, 608, inner - 141, 36},
                  cut.parent.empty() ? tr("cut.pick_parent")
                  : cut.local        ? tr("cut.local_cuts")
                                     : utf8(cut.parent),
                  12);
#endif
        }
        confirm(tr(embedded && cut.parent.empty() ? "cut.destination" : "cut.createSingle"),
                [this, close, create_file] {
                    auto spec = cut.single_preset().spec();
                    spec.name = cut.fields[0];
                    if (cut.films.format == FilmPicker::clip_format || cut.films.format == FilmPicker::spider_format) {
                        create_file(std::move(spec));
                        return;
                    }
                    auto single = Project::create_single(spec, opts.open);
                    close();
                    open_project(std::move(single));
                });
    } else if (page == CutPage::Timeline) {
        field(0, 0, 0, inner, 112, tr("timing.name"));
        field(6, 0, 45, inner, 112, tr("cut.fps"));
        duration(90);
        if (project.sheet())
            dropdown(15907, body, {0, 135, inner, 36}, {tr("timing.empty"), tr("timing.copyPage")}, cut.copy_exposures,
                     [this](auto i) { cut.copy_exposures = i != 0; });
        label(15909, body, {0, project.sheet() ? 177.f : 135.f, inner, 31},
              tr(project.sheet()            ? "timing.share"
                 : project.folder_project() ? "timing.fromFolder"
                                            : "timing.firstPage"),
              12);
        confirm(tr((project.clip_file() ? "timing.addClip" : "timing.newPage")), [this, close] {
            const auto count = cut.duration_frames(), fps = count_value(cut.fields[6]);
            if (fps > UINT16_MAX || count < 4 || count > score_max_frames)
                throw std::invalid_argument(tr("cut.range"));
            project.remember_timeline(bank, track, frame);
            project.add_timeline(cut.fields[0], count, fps, cut.copy_exposures, cut.bank);
            close();
            select_timeline(project.current_timeline(), true);
        });
    } else if (page == ClipSave || page == ClipExport || page == SpiderSave) {
        const bool spider = page == SpiderSave;
        field(0, 0, 0, inner - 68, 98, tr("clip.fileName"));
        label(15914, body, {inner - 66, 0, 66, 35}, spider ? ".spider" : ".clip", 14);
        const bool protect = page == ClipSave && project.requires_clip_copy();
        label(15909, body, {0, 44, inner, 26},
              tr(spider    ? "spider.contents"
                 : protect ? "clip.protectSource"
                           : "clip.contents"),
              12);
        label(15910, body, {0, 73, inner, 26},
              tr(spider             ? (project.can_attach_spider() ? "spider.working" : "spider.copy")
                 : page == ClipSave ? "clip.working"
                                    : "clip.copy"),
              12);
        const auto media_hint = page == ClipSave ? "clip.keepMedia" : "clip.omitMedia";
        if (!spider)
            label(15911, body, {0, 102, inner, 26},
                  tr(project.media().all_tracks().empty() ? "clip.raster" : media_hint), 12);
        label(15912, body, {0, 135, inner, 29}, cut.parent.empty() ? tr("cut.pick_parent") : utf8(cut.parent), 12);
#ifndef __ANDROID__
        button(15913, body, {0, 173, half, 36}, tr("cut.destination"), [this] { choose_cut_parent(); });
#endif
        confirm(tr(cut.parent.empty()                                            ? "cut.destination"
                   : page == ClipSave || (spider && project.can_attach_spider()) ? "cut.save"
                                                                                 : "cut.export"),
                [this] { publish_cut(); });
    } else if (page == Create) {
        const bool clip = cut.films.format == FilmPicker::clip_format;
        field(0, 0, 0, inner - 140, 98, tr("cut.name"));
        constexpr std::array<std::size_t, 4> formats{1, FilmPicker::clip_format, 2, 0};
        dropdown(15906, body, {inner - 132, 0, 132, 35}, {".star", ".clip", ".zip", tr("save.folder")},
                 std::ranges::find(formats, cut.films.format) - formats.begin(), [this, formats](auto i) {
                     cut.films.format = formats.at(i);
                     auto name = path_of(cut.fields[0]);
                     if (cut_io::project_archive(name) || ascii_lower(utf8(name.extension())) == ".clip")
                         cut.fields[0] = utf8(name.replace_extension());
                     rebuild = true;
                 });
        if (!cut.preset)
            cut.preset = std::make_shared<CutPresetForm>();
        cut_preset_controls(body, inner);
        mode_picker(89);
        bank_picker(89);
        const char* names[]{
            "cut.scene", "cut.number", "dialogs.width_px", "dialogs.height_px",  "dialogs.resolution_dpi",
            "cut.fps",   "cut.frames", "cut.tracks",       "cut.first_drawings", "cut.hold"};
        for (int i = 0; i < 6; ++i)
            field(i + 1, (i % 2) * (half + 12), 134 + 43.f * (i / 2), half, std::min(110.f, half * .55f), tr(names[i]));
        duration(263);
        if (cut.preset->structure)
            label(15948, body, {0, 306, half, 35},
                  cut.fields[8] + tr("cut.tracks_count") + "  ·  " + tr("film.fixed") + " " +
                      std::to_string(cut.preset->structure->fixed.size()),
                  12);
        for (int i = cut.preset->structure ? 8 : 7; i < 10; ++i)
            field(i + 1, ((i - 7) % 2) * (half + 12), 306 + 43.f * ((i - 7) / 2), half, std::min(110.f, half * .55f),
                  tr(names[i]));
        button(
            15955, body, {half + 12, 349, half, 35}, tr("animationPaper.title"),
            [this] {
                cut.page = CutPage::PaperFrames;
                cut.creating_frames = true;
                rebuild = true;
            },
            cut.frames_on_paper.has_value());
        cut_preset_target(body, inner);
        label(15910, body, {0, 434, inner, 24},
              tr(clip               ? "clip.working"
                 : cut.films.format ? "cut.working_contents"
                                    : "cut.directory_contents"),
              12);
#ifdef __ANDROID__
        label(15912, body, {0, 466, inner, 36}, tr("cut.local_cuts"), 12);
#else
        button(15913, body, {0, 466, 134, 36}, tr("cut.destination"), [this] { choose_cut_parent(); });
        auto destination = cut.parent.empty() ? tr("cut.pick_parent")
                           : cut.local        ? tr("cut.local_cuts")
                                              : utf8(cut.parent);
        label(15912, body, {141, 466, inner - 141, 36}, destination, 12);
#endif
        confirm(tr("cut.create_working"),
                [this, create_file] { create_file(cut.creation_spec(cut.preset->structure)); });
    } else if (page == Add) {
        mode_picker(2);
        label(15909, body, {half + 12, 2, half, 36},
              bank_label(bank) + "    " +
                  decode_native_preference_text(layers(project.sheet()->data(), bank).at(track).name,
                                                project.encoding()));
        field(0, 0, 49, inner, 126, tr("cut.drawing_number"));
        field(1, 0, 96, inner, 126, tr("cut.start"));
        label(15910, body, {0, 141, inner, 30}, tr("cut.add_tip"), 12);
        confirm(tr("cut.add"), [this, close] {
            auto at = count_value(cut.fields[1]) - 1;
            auto id = project.add_drawing(bank, track, std::size_t(at), cut.fields[0], cut.vector);
            close();
            frame = std::size_t(at);
            unbound = false;
            timeline_selection.clear();
            resolve_tool();
            if (xview.open)
                focus_cell({bank, track, frame});
            request(id, true);
            refresh();
        });
    } else if (page == Save || page == Export) {
        field(0, 0, 0, inner, 104, tr("cut.name"));
        if (page == Export) {
            label(24820, body, {0, 46, 102, 36}, tr("cut.format"));
            std::vector<std::string> formats{tr("cut.native"), tr("cut.star_file"), tr("cut.zip_file")};
            if (!cut.films.selection)
                formats.emplace_back("CLIP STUDIO PAINT (.clip)");
            dropdown(24821, body, {104, 46, inner - 104, 36}, std::move(formats), cut.films.format, [this](auto n) {
                cut.films.format = n;
                auto name = path_of(cut.fields[0]);
                if (cut_io::project_archive(name) || ascii_lower(utf8(name.extension())) == ".clip")
                    cut.fields[0] = utf8(name.replace_extension());
                rebuild = true;
            });
            if (!cut.films.format) {
                label(15909, body, {0, 90, half, 36}, tr("cut.xdts_bank"));
                bank_picker(90);
            }
        }
        float row = page == Save ? 46 : cut.films.format ? 92 : 136;
        const bool as_clip = page == Export && cut.films.format == FilmPicker::clip_format;
        if (as_clip)
            label(24822, body, {0, row, inner, 36}, tr("clip.contents"), 12);
        else
            film_filter(body, {0, row, inner, 36});
        row += 47;
        if (page == Export && !as_clip) {
            button(
                RenameDelivery, body, {0, row, inner, 34}, tr("export.names"), [this] { edit_export_names(); },
                !cut.films.names.empty(), !cut.films.counts.empty());
            row += 43;
        }
        const char* caption = as_clip                            ? "clip.raster"
                              : cut.films.selection              ? "cut.selected_help"
                              : page == Save || cut.films.format ? "cut.working_contents"
                                                                 : "cut.contents";
        label(15910, body, {0, row, inner, 25}, tr(caption), 12);
        if (cut.missing)
            label(15911, body, {0, row + 28, inner, 23}, std::to_string(cut.missing) + tr("cut.missing"), 12);
        label(15912, body, {0, row + 55, inner, 25},
              cut.parent.empty()
                  ? tr("cut.pick_parent")
                  : (cut.local ? tr(page == Export ? "cut.local_exports" : "cut.local_cuts") : utf8(cut.parent)),
              12);
#ifndef __ANDROID__
        button(15913, body, {0, row + 86, half, 37}, tr("cut.destination"), [this] { choose_cut_parent(); });
#endif
#ifdef RETAS_IPAD
        button(
            15914, body, {half + 12, row + 86, half, 37}, tr("cut.on_ipad"),
            [this, page] {
                cut.parent = local_parent(page == Export);
                cut.local = true;
                cut.fields[0] = suggested(cut.parent, cut.fields[0]);
                rebuild = true;
            },
            cut.local);
#endif
        confirm(cut.parent.empty() ? tr("cut.destination")
                                   : tr(cut.films.selection ? "cut.export_selected"
                                        : page == Save      ? "cut.save"
                                                            : "cut.export"),
                [this] { publish_cut(); });
    } else if (page == Local) {
        std::vector<std::string> names;
        for (const auto& file : cut.locals)
            names.push_back(utf8(file.parent_path().filename()) + "  /  " + utf8(file.filename()));
        if (names.empty())
            label(15909, body, {0, 20, inner, 35}, tr("cut.no_local"));
        else
            dropdown(15909, body, {0, 16, inner, 39}, names, cut.selected, [this](auto n) { cut.selected = n; });
#ifdef __ANDROID__
        const auto selected = cut.selected < cut.locals.size() ? cut.locals[cut.selected] : fs::path{};
        button(
            15910, body, {0, 75, inner, 42}, tr("cut.files_copy"),
            [selected] { android::export_project(utf8(selected), tr("cut.files_copied"), tr("cut.files_failed")); },
            false, cut_io::project_archive(selected));
#else
        label(15910, body, {0, 79, inner, 42}, tr("cut.files"), 13);
#endif
        confirm(
            tr("key_manager.open_project"),
            [this, close] {
                auto chosen = cut.locals.at(cut.selected);
                close();
                open(chosen);
            },
            !cut.locals.empty());
    } else if (page == Complete) {
        label(15909, body, {0, 0, inner, 30}, utf8(cut.completed.filename()), 16);
        label(15910, body, {0, 35, inner, 30},
              tr(ascii_lower(utf8(cut.completed.extension())) == ".clip" ? "clip.contents"
                 : cut.films.selection                                   ? "cut.selected_help"
                 : cut_io::project_archive(cut.completed)                ? "cut.working_contents"
                                                                         : "cut.contents"),
              13);
        label(15911, body, {0, 69, inner, 28}, cut.local ? tr("cut.local_exports") : utf8(cut.completed.parent_path()),
              12);
        label(15912, body, {0, 101, inner, 25},
              cut.missing ? std::to_string(cut.missing) + tr("cut.missing") : tr("cut.original"), 12);
        confirm(tr("dialogs.done"), close);
    } else if (page == ClearRecording) {
        label(15909, body, {0, 7, inner, 30}, project_label(*this), 16);
        label(15910, body, {0, 42, inner, 42}, tr("record.confirm"), 13);
        button(15911, body, {0, 93, half, 34}, tr("dialogs.cancel"), close);
        confirm(tr("record.clear_now"), [this, close] {
            if (recording)
                recording->clear();
            close();
        });
    } else if (page == Close) {
        label(15909, body, {0, 7, inner, 29},
              tr(project.modified()         ? "dialogs.unsaved_drawings_or_timing"
                 : project.light_modified() ? "pager.unsaved"
                                            : "cut.close_prompt") +
                  "   " + project_label(*this),
              16);
        label(15910, body, {0, 42, inner, 27},
              tr((project.modified() || project.light_modified()) ? "dialogs.closing_now_discards_these_changes"
                                                                  : "cut.exit_help"),
              12);
        if (project.modified() || project.light_modified())
            button(
                15911, body, {0, 85, half, 39}, tr("cut.save"),
                [this, close] {
                    close();
                    save_all();
                },
                true);
        confirm(tr((project.modified() || project.light_modified()) ? "cut.discard" : "liquid.leave"),
                [this] { close_cut(); });
    }
    scene().set_vertical_scroll(body, desired - 113, page == Single ? cut.paper.scroll : 0);
}
}  // namespace retas::studio
