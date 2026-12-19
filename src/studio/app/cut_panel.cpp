#include "app.hpp"
#include "../project/labels.hpp"
#include "../project/cut_io.hpp"
#ifdef __ANDROID__
#include "../../platform/android.hpp"
#endif
#include <algorithm>
#include <charconv>
#include <cstdlib>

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
int positive(std::string_view text) {
    int value{};
    auto [p, err] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (err != std::errc{} || p != text.data() + text.size() || value <= 0)
        throw std::invalid_argument(tr("dialogs.enter_a_positive_integer"));
    return value;
}
fs::path project_name(std::string_view value) {
    auto name=cut_io::component(value);
    if (!cut_io::project_archive(name))
        name += ".star";
    return name;
}
std::string suggested(const fs::path& dir, const std::string& base) {
    auto value = base;
    if (!dir.empty()) {
        for (std::size_t i = 2; fs::exists(dir / cut_io::component(value))||fs::exists(dir/project_name(value)); ++i)
            value = base + "-" + std::to_string(i);
    }
    return value;
}
std::string bank_label(ScoreBank bank) {
    return tr(bank == ScoreBank::Primary ? "inspector.key_animation" : "inspector.inbetween");
}
} // namespace
void App::cut_page(CutPage page) {
    if (dialog || opening.valid() || gesture || helper_drag || xview.adding.valid())
        return;
    const bool layer_edit = page == Layer || page == Plane || page == NewLayer || page == NewPlane;
    if (page != None && page != Menu && page != Create && (cut.job.valid() || (layer_edit ? writing_files() : writing()))) {
        message(tr("app.wait_for_background_saves_to_finish"));
        return;
    }
    close_popup_panel();
    cut.page = page;
    cut.films={};
    cut.error.clear();
    cut.locals.clear();
    cut.selected = 0;
    cut.bank = bank;
    cut.vector = mode != Mode::PaintMan;
    cut.fields = {};
    cut.local = false;
    cut.parent.clear();
    cut.missing = 0;
    rebuild = true;
    if (page == None)
        return;
    if (page==Convert || page==Revert || page==Type) {
        if(!project.editable()) { cut.page=None; return; }
        cut.drawing=project.key(project.active_id());
        cut.edit_text=cut.line=false;
        cut.use_ink=true;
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
            cut.correction_paper=true;
            cut.layer_family = d.dga ? 0x22100000u : 0x10000100u;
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
            const auto& style=d.layers.at(index).common;
            cut.plane_color=cut.original_color=style.color;
            cut.correction_paper=bool(style.flags[4]) && bool(style.color>>48);
            cut.plane_hue=hue;cut.color_page=0;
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
            cut.plane_hue=hue;
            read_name(d.active_plane()->common.name);
        }
        return;
    }
    if (page == Create) {
        cut.parent = local_parent(false);
        cut.local = !cut.parent.empty();
        if (!cut.local && project.working_cut())
            cut.parent = project.packed()?project.source_path().parent_path():project.root().parent_path();
        cut.fields = {suggested(cut.parent, "C-001-0001"), "1", "1", "1920", "1080", "144", "24", "24", "1", "1", "2"};
        cut.bank = ScoreBank::Derived;
    } else if (page == Add) {
        if (!project.sheet()) {
            cut.page = Menu;
            return;
        }
        if (!project.active_id()) {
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
        if(page==Save&&!project.source_path().empty())name+="-copy";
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
                if (!item.is_symlink() && item.is_regular_file() && cut_io::project_archive(item.path())) {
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
                    if (fs::is_regular_file(file.symlink_status()) && cut_io::project_archive(file.path()))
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
            if (cut.page != Create)
                cut.fields[0] = suggested(cut.parent, cut.fields[0]);
        } catch (const std::exception& e) {
            cut.error = tr(e.what());
        }
        rebuild = true;
    });
}
void App::publish_cut() {
    if (cut.job.valid() || writing() || dialog || opening.valid())
        return;
    if (cut.parent.empty()) {
        choose_cut_parent();
        return;
    }
    auto name=cut_io::component(cut.fields[0]);
    if (cut.page==Save) name=project_name(cut.fields[0]);
    else if (cut.films.format) {
        if (cut_io::project_archive(name)) name.replace_extension();
        name += cut.films.format==1 ? ".star" : ".zip";
    }
    const auto path=cut.parent/name;
    if (fs::symlink_status(path).type() != fs::file_type::not_found)
        throw std::invalid_argument(tr("cut.exists"));
    const auto& filter=cut.films.selection;
    cut.work_save = !filter && cut.page == Save && project.root().empty() && project.sheet_path().empty();
    if (filter)
        cut.job=project.export_tracks(path,cut.bank,*filter,preferences_.saved_minimum_width,stored_profile());
    else
        cut.job=project.publish_cut(path,cut.bank,cut.work_save,preferences_.saved_minimum_width,stored_profile());
    cut.page = None;
    rebuild = true;
    message(tr("cut.writing"));
}
void App::finish_publish() {
    using namespace std::chrono_literals;
    if (cut.job.valid() && cut.job.wait_for(0ms) == std::future_status::ready) {
        try {
            auto result = cut.job.get();
            if (result.working || result.package) {
                if (result.working)
                    home.session = true;
                else if (!result.project_file.empty() && opts.capture.empty())
                    home.remember({result.project_file,utf8(result.project_file.stem())});
            }
            cut.completed = result.project_file;
            cut.missing = result.missing_labels;
            if (result.working) {
                project.finish_cut(std::move(result));
                if(!project.modified())clear_write_error();
                remember_recent();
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
            if(cut.work_save)fail_saves(e,write_destination());
            cut.error = cut.work_save?save_error:tr(e.what());
            if ((!scene().modal() || scene().contains(15901)) && !cut.visible() && !dialog && !motion)
                cut.page = cut.work_save ? Save : Export;
            message(tr("cut.failed") + cut.error);
        }
        rebuild = true;
    }
    if (cut.save_again && !xview.adding.valid() && !cut.job.valid() && !writing() && !gesture && !helper_drag && !dialog &&
        !opening.valid()) {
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
    if(cut.page==LightTint) {
        light_tint_dialog(viewport);
        return;
    }
    if (cut.films.open && (cut.page==Save || cut.page==Export)) {
        film_picker(viewport);
        return;
    }
    if(cut.page==Revert||cut.page==Convert||cut.page==Type) {
        paper_action_dialog(viewport);
        return;
    }
    if (cut.page == NewLayer || cut.page == NewPlane || cut.page == Layer || cut.page == Plane) {
        layer_dialog(viewport);
        return;
    }
    const auto page = cut.page;
    const auto w = std::min(viewport.w - 20, 556.f);
    const float desired = page == Create   ? 542
                          : page == Menu   ? 531
                          : page == Export ? 449
                          : page == Save   ? 355
                          : page == Add    ? 297
                                           : 254;
    const auto h = std::min(viewport.h - 24, desired);
    const float top = (viewport.h - h) *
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
    Widget shell{Dlg, 0, Kind::Modal, {(viewport.w - w) / 2, top, w, h}, 50};
    shell.translucent = preferences_.placement != GlassPlacement::Off;
    shell.radius = 20;
    shell.on_event = [close](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Dismiss)
            close();
    };
    put(shell);
    const auto title = page == Create     ? "cut.new"
                       : page == Add      ? "cut.add"
                       : page == Export   ? "cut.export"
                       : page == Save     ? "star.save_as"
                       : page == Close    ? "liquid.leave"
                       : page == Local    ? "cut.local"
                       : page == Complete ? "cut.finished"
                                          : "cut.project";
    label(15901, Dlg, {21, 10, w - 80, 38}, tr(title), 20);
    icon(15902, Dlg, {w - 51, 11, 34, 34}, Glyph::Close, tr("dialogs.cancel"), close, false, true, 17);
    const Id body = 15903;
    put({body, Dlg, Kind::Group, {17, 54, w - 26, h - 109}});
    const auto inner = w - 40, half = (inner - 12) / 2;
    const float bottom = h - 49;
    auto field = [&](unsigned index, float x, float y, float width, float caption, std::string label_text) {
        label(15920 + index, body, {x, y, caption - 4, 34}, std::move(label_text), 13);
        Widget input{
            15940 + index, body, Kind::TextField, {x + caption, y, width - caption, 35}, 0, cut.fields[index]};
        input.accessible_name = scene().get(15920 + index).text;
        input.on_event = [this, index](auto& s, auto id, const auto& e) {
            if (e.type == ui::Input::Change) {
                cut.fields[index] = s.get(id).text;
                if (!index && cut.page==Export) {
                    const auto name=ascii_lower(cut.fields[index]);
                    const std::size_t type=name.ends_with(".star") ? 1 : name.ends_with(".zip") ? 2 : 0;
                    if (type && type!=cut.films.format) {
                        cut.films.format=type;
                        rebuild=true;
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
            15904,
            Dlg,
            {w - 164, bottom, 144, 36},
            std::move(label),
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
            true,
            enabled);
    };
    label(15905, Dlg, {17, bottom, w - 190, 35}, cut.error, 12);
    auto mode_picker = [&](float y) {
        dropdown(15907,
                 body,
                 {0, y, half, 36},
                 {tr("dialogs.stylos_vector_dga"), tr("dialogs.paintman_raster_cel")},
                 !cut.vector,
                 [this](auto n) { cut.vector = n == 0; });
    };
    auto bank_picker = [&](float y) {
        dropdown(15908,
                 body,
                 {half + 12, y, half, 36},
                 {bank_label(ScoreBank::Primary), bank_label(ScoreBank::Derived)},
                 cut.bank == ScoreBank::Derived,
                 [this](auto n) { cut.bank = n ? ScoreBank::Derived : ScoreBank::Primary; });
    };
    if (page == Menu) {
        const auto title = project.cut_name().empty() ? tr("cut.untitled") : project.cut_name();
        const auto total = project.drawings().size();
        label(15909,
              body,
              {2, 0, inner - 139, 25},
              title + (project.modified() ? "  •  " : "    ") + std::to_string(total) + tr("previews.drawings"),
              14);
        button(
            15981,
            body,
            {inner - 136, 0, 136, 27},
            tr("cut.example"),
            [this, close] {
                close();
                dispatch_shortcut("STUDIO_EXAMPLE");
            },
            false,
            !project.modified() && !project.light_modified() && !writing() && !cut.job.valid());
        float row = 32;
        auto line =
            [&](int id, std::string text, std::function<void()> action, bool enabled = true, bool accent = false) {
                const auto y = row + (id / 2) * 45;
                button(
                    15960 + id,
                    body,
                    {(id % 2) * (half + 12), y, half, 39},
                    std::move(text),
                    [this, close, action] {
                        close();
                        action();
                    },
                    accent,
                    enabled);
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
            5,
            tr(xview.open ? "xsheet.to_paper" : "xsheet.on_canvas"),
            [this] { toggle_sheet(); },
            project.sheet());
        line(6, tr("cut.save"), [this] { save_all(); }, ready);
        line(
            7,
            tr("cut.export"),
            [this] { cut_page(Export); },
            project.sheet() && project.active_id() && ready,
            true);
        line(8, tr("inspector.export_xdts"), [this] { sheet_file(true); }, project.sheet() && ready);
        line(9, tr("key_manager.playback_settings"), [this] { open_motion_options(); }, project.sheet() && ready);
        line(10, tr("liquid.title"), [this] {
            liquid.settings = true;
            liquid.gesture_tab = true;
        });
        line(11, tr("liquid.leave"), [this] { cut_page(Close); }, ready);
        line(12,tr("star.save_as"),[this]{cut_page(Save);},ready&&project.sheet()&&project.active_id());
        line(13,tr("movie.title"),[this]{open_movie();},project.sheet() && !opening.valid());
        line(14,tr("key_manager.export_finished_image"),[this] { open_finish(); },!project.drawings().empty());
        line(15,tr("batch.lines"),[this] { open_batch(true); },!project.drawings().empty());
        label(15989,body,{0,396,inner,21},project.root().empty()?tr("cut.memory"):
              utf8(project.packed()?project.source_path():project.root()),12);
        confirm(tr("liquid.return"), close);
    } else if (page == Create) {
        field(0, 0, 0, inner, 98, tr("cut.name"));
        mode_picker(45);
        bank_picker(45);
        const char* names[]{"cut.scene",
                            "cut.number",
                            "dialogs.width_px",
                            "dialogs.height_px",
                            "dialogs.resolution_dpi",
                            "cut.fps",
                            "cut.frames",
                            "cut.tracks",
                            "cut.first_drawings",
                            "cut.hold"};
        for (int i = 0; i < 10; ++i)
            field(i + 1, (i % 2) * (half + 12), 90 + 43.f * (i / 2), half, 110, tr(names[i]));
        label(15909, body, {0, 305, inner, 25}, tr("cut.last_hold"), 12);
        label(15910, body, {0, 331, inner, 24}, tr("cut.working_contents"), 12);
#ifdef __ANDROID__
        label(15912, body, {0, 364, inner, 36}, tr("cut.local_cuts"), 12);
#else
        button(15913, body, {0, 364, 134, 36}, tr("cut.destination"), [this] { choose_cut_parent(); });
        auto destination = cut.parent.empty() ? tr("cut.pick_parent")
                           : cut.local ? tr("cut.local_cuts") : utf8(cut.parent);
        label(15912, body, {141, 364, inner - 141, 36}, destination, 12);
#endif
        confirm(tr("cut.create_working"), [this] {
            auto v = [this](int i) { return positive(cut.fields[i]); };
            int fps = v(6);
            if (fps > UINT16_MAX || v(7) > score_max_frames || v(7) < 4 || v(8) > score_max_layers)
                throw std::invalid_argument(tr("cut.range"));
            if (std::int64_t(v(9) - 1) * v(10) >= v(7))
                throw std::invalid_argument(tr("cut.too_short"));
            CutSpec spec{cut.fields[0],
                         cut.fields[1],
                         cut.fields[2],
                         v(3),
                         v(4),
                         v(8),
                         v(7),
                         v(9),
                         v(10),
                         double(v(5)),
                         std::uint16_t(fps),
                         cut.bank,
                         cut.vector};
            const auto name = project_name(spec.name);
            spec.name=utf8(name.stem());
            if (cut.parent.empty()) {
                choose_cut_parent();
                return;
            }
            auto path = cut.parent / name;
            if (fs::symlink_status(path).type() != fs::file_type::not_found)
                throw std::invalid_argument(tr("cut.exists"));
            opening = std::async(std::launch::async,
                                 [spec = std::move(spec), opts = opts.open, path = std::move(path),
                                  minimum = preferences_.saved_minimum_width] {
                                     auto project = Project::create_cut(spec, opts);
                                     project.finish_cut(project.publish_cut(path, spec.bank, true, minimum).get());
                                     return project;
                                 });
            cut.creating = true;
            cut.page = None;
            rebuild = true;
            message(tr("cut.creating"));
        });
    } else if (page == Add) {
        mode_picker(2);
        label(15909,
              body,
              {half + 12, 2, half, 36},
              bank_label(bank) + "    " +
                  decode_native_preference_text(layers(project.sheet()->data(), bank).at(track).name,
                                                project.encoding()));
        field(0, 0, 49, inner, 126, tr("cut.drawing_number"));
        field(1, 0, 96, inner, 126, tr("cut.start"));
        label(15910, body, {0, 141, inner, 30}, tr("cut.add_tip"), 12);
        confirm(tr("cut.add"), [this, close] {
            auto at = positive(cut.fields[1]) - 1;
            auto id = project.add_drawing(bank, track, std::size_t(at), cut.fields[0], cut.vector);
            close();
            frame = std::size_t(at);
            unbound = false;
            timeline_selection.clear();
            mode_change(cut.vector ? Mode::Stylos : Mode::PaintMan);
            if (xview.open)
                focus_cell({bank, track, frame});
            request(id, true);
            refresh();
        });
    } else if (page == Save || page == Export) {
        field(0, 0, 0, inner, 104, tr("cut.name"));
        if (page == Export) {
            label(24820,body,{0,46,102,36},tr("cut.format"));
            dropdown(24821,body,{104,46,inner-104,36},
                     {tr("cut.native"),tr("cut.star_file"),tr("cut.zip_file")},cut.films.format,[this](auto n){
                cut.films.format=n;
                auto name=path_of(cut.fields[0]);
                if (cut_io::project_archive(name)) cut.fields[0]=utf8(name.replace_extension());
                rebuild=true;
            });
            if (!cut.films.format) {
                label(15909, body, {0,90,half,36}, tr("cut.xdts_bank"));
                bank_picker(90);
            }
        }
        float row=page==Save ? 46 : cut.films.format ? 92 : 136;
        film_filter(body,{0,row,inner,36});
        row+=47;
        const char* caption=cut.films.selection ? "cut.selected_help" :
                           page == Save || cut.films.format ? "cut.working_contents" : "cut.contents";
        label(15910,body,{0,row,inner,25},tr(caption),12);
        if (cut.missing)
            label(15911, body, {0, row + 28, inner, 23}, std::to_string(cut.missing) + tr("cut.missing"), 12);
        label(15912,
              body,
              {0, row + 55, inner, 25},
              cut.parent.empty()
                  ? tr("cut.pick_parent")
                  : (cut.local ? tr(page == Export ? "cut.local_exports" : "cut.local_cuts") : utf8(cut.parent)),
              12);
#ifndef __ANDROID__
        button(15913, body, {0, row + 86, half, 37}, tr("cut.destination"), [this] { choose_cut_parent(); });
#endif
#ifdef RETAS_IPAD
        button(
            15914,
            body,
            {half + 12, row + 86, half, 37},
            tr("cut.on_ipad"),
            [this, page] {
                cut.parent = local_parent(page == Export);
                cut.local = true;
                cut.fields[0] = suggested(cut.parent, cut.fields[0]);
                rebuild = true;
            },
            cut.local);
#endif
        confirm(cut.parent.empty() ? tr("cut.destination") : tr(cut.films.selection ? "cut.export_selected" :
                 page == Save ? "cut.save" : "cut.export"),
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
        button(15910, body, {0, 75, inner, 42}, tr("cut.files_copy"), [selected] {
            android::export_project(utf8(selected), tr("cut.files_copied"), tr("cut.files_failed"));
        }, false, cut_io::project_archive(selected));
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
        label(15910, body, {0, 35, inner, 30}, tr(cut.films.selection?"cut.selected_help":cut_io::project_archive(cut.completed)?"cut.working_contents":"cut.contents"), 13);
        label(15911,
              body,
              {0, 69, inner, 28},
              cut.local ? tr("cut.local_exports") : utf8(cut.completed.parent_path()),
              12);
        label(15912,
              body,
              {0, 101, inner, 25},
              cut.missing ? std::to_string(cut.missing) + tr("cut.missing") : tr("cut.original"),
              12);
        confirm(tr("dialogs.done"), close);
    } else if (page == Close) {
        label(15909,
              body,
              {0, 7, inner, 29},
              tr(project.modified() ? "dialogs.unsaved_drawings_or_timing" : project.light_modified() ? "pager.unsaved" : "cut.close_prompt") +
                  "   " + project_label(*this),
              16);
        label(15910,
              body,
              {0, 42, inner, 27},
              tr((project.modified()||project.light_modified()) ? "dialogs.closing_now_discards_these_changes" : "cut.exit_help"),
              12);
        if (project.modified() || project.light_modified())
            button(
                15911,
                body,
                {0, 85, half, 39},
                tr("cut.save"),
                [this, close] {
                    close();
                    save_all();
                },
                true);
        confirm(tr((project.modified()||project.light_modified()) ? "cut.discard" : "liquid.leave"), [this] { close_cut(); });
    }
    scene().set_vertical_scroll(body, desired - 113, 0);
}
} // namespace retas::studio
