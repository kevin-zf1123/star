#include "app.hpp"
#include "film_catalog.hpp"
#include "../media/clip.hpp"
#include "../media/projected_image.hpp"
#include "../../document/layer_groups.hpp"
#include "retas/native_preference_host.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

namespace retas::studio {
namespace {
using ui::Rect;
using ui::Id;
using ui::Point;
using ui::Input;
using ui::Kind;
using ui::Widget;
using namespace std::chrono_literals;
constexpr float line = 35;

ImportedFilm read_cel_image(const fs::path& path, const BaseInfo& page, NativePreferenceEncoding encoding) {
    const auto name = utf8(path.stem());
    DocumentData data;
    auto ext = ascii_lower(utf8(path.extension()));
    if (ext == ".clip") {
        if (auto document = media::read_clip_still(path, encoding); document && document->still)
            data = std::move(*document->still);
    } else if (ext == ".cel" || ext == ".dga")
        data = decode_cel(read_file(path));
    else {
        bool simplified = false;
        data = media::editable_document(path, encoding, simplified);
    }
    if (!data.layers.empty() && data.base.width() == page.width() && data.base.height() == page.height() &&
        (data.base.dpi == page.dpi || (!data.dga && ext != ".cel"))) {
        // RGB layers are already in image pixels. A scan's DPI tag must
        // not flatten a layered PSD that fits the existing sheet.
        data.base = page;
        return {name, std::move(data)};
    }
    // Fit large scans on the existing sheet. Smaller images retain the
    // original pixel size, centred on the paper, with no white backing.
    auto image = data.layers.size() == 1 && data.active_plane() && data.active_plane()->raster &&
                         !data.layers.front().appearance.draws_effect() && data.active_plane()->raster->can_edit()
                     ? media::material_texture(*data.active_plane()->raster)
                     : media::subview_image(path).picture;
    if (!image || !image->width || !image->height)
        throw std::invalid_argument("film.invalidDrop");
    auto out = make_document(page.width(), page.height(), 32, page.dpi);
    out.base = page;
    auto& layer = out.layers.front();
    try {
        auto encoded = encode_native_preference_text(name, encoding);
        if (!encoded.empty() && encoded.size() <= 255)
            layer.common.name = std::move(encoded);
    } catch (const std::exception&) {
        // The CLIP cel name remains Unicode even on a legacy code page.
    }
    const auto scale = std::min({1., double(page.width()) / image->width, double(page.height()) / image->height});
    const double w = image->width * scale, h = image->height * scale;
    auto place = Homography::translate(std::floor((page.width() - w) * .5), std::floor((page.height() - h) * .5)) *
                 Homography::scale(w, h);
    auto& plane = layer.planes.front();
    plane.raster = media::place_material(*image, place, *plane.raster);
    plane.pixels_changed = true;
    return {name, std::move(out)};
}
struct Entry {
    std::string key, title, detail;
    Glyph icon{Glyph::Folder};
    unsigned level{};
    bool branch{}, open{};
    CelDestination destination;
    DrawingId film{};
    std::optional<std::size_t> layer;
    std::optional<unsigned> tag;
    bool accepts{true};
};
using Entries = std::vector<Entry>;

Entries clip_entries(const Project& project, const FileView& view, const TimelineStage& stage) {
    Entries rows;
    auto add = [&](Entry entry, bool collapsed = false) {
        entry.open = entry.branch && (view.clip_folds.contains(entry.key) == collapsed);
        rows.push_back(std::move(entry));
        return rows.back().open;
    };
    const auto folder_key = [](StageId id) { return "folder/" + std::to_string(id); };
    const auto title = [](const Drawing& d) {
        return d.clip_name.empty() ? utf8(path_of(d.name).stem()) : d.clip_name;
    };
    std::map<StageId, std::vector<const Drawing*>> loose;
    std::map<FilmTrack, std::vector<const Drawing*>> films;
    for (auto& film : project.drawings()) {
        if (film.pinned)
            continue;
        if (film.loose_parent)
            loose[*film.loose_parent].push_back(&film);
        else
            films[{film.bank, film.track}].push_back(&film);
    }
    const auto draw = [&](auto&& self, const Drawing& film, CelDestination to, unsigned depth,
                          bool still = false) -> void {
        const auto base = "cel/" + std::to_string(film.id);
        if (!still && !add({base,
                            title(film),
                            film.loose_parent ? tr("film.unexposed") : film.number,
                            Glyph::Film,
                            depth,
                            true,
                            false,
                            to,
                            film.id,
                            {},
                            {},
                            !film.stationary},
                           true))
            return;
        const auto& data = film.document->data;
        folders::Tree tree(data);
        auto artwork = [&](auto&& visit, std::uint64_t parent, unsigned level, CelDestination destination) -> void {
            const auto& children = tree.at(parent).children;
            for (auto j = children.rbegin(); j != children.rend(); ++j) {
                if (j->folder) {
                    const auto& g = tree.at(j->folder).value;
                    const auto key = base + "/g" + std::to_string(g.id);
                    const auto target = still ? CelDestination{{}, g.id} : destination;
                    if (add({key,
                             g.name,
                             std::to_string(g.opacity) + "%",
                             Glyph::Folder,
                             level,
                             true,
                             false,
                             target,
                             film.id,
                             {},
                             g.label,
                             !film.stationary},
                            g.collapsed)) {
                        visit(visit, g.id, level + 1, target);
                        if (still)
                            for (auto* image : loose[g.id])
                                self(self, *image, target, level + 1);
                    }
                } else {
                    const auto i = j->layer;
                    const auto& layer = data.layers.at(i);
                    std::string name;
                    try {
                        name = decode_native_preference_text(layer.common.name, project.encoding());
                    } catch (const std::exception&) {
                    }
                    if (name.empty())
                        name = tr("layers.properties") + " " + std::to_string(i + 1);
                    add({base + "/l" + std::to_string(layer.common.runtime_identity), name,
                         std::to_string(layer.common.opacity) + "%",
                         layer.appearance.mask ? Glyph::Mask : Glyph::Layers, level, false, false, destination, film.id,
                         i, layer.appearance.label, !film.stationary});
                }
            }
        };
        artwork(artwork, 0, depth + unsigned(!still), to);
    };
    if (!add({"root", utf8(project.source_path().filename()), tr("files.clipRoot"), Glyph::Folder, 0, true}))
        return rows;
    auto visit = [&](auto&& self, StageId parent, unsigned level) -> void {
        auto children = stage.children(parent);
        for (auto child = children.rbegin(); child != children.rend(); ++child) {
            const auto& node = *stage.find(*child);
            if (node.group()) {
                const CelDestination target{{}, node.id};
                if (add({folder_key(node.id), node.title, node.kind == StageKind::Camera ? tr("stage.newCamera") : "",
                         Glyph::Folder, level, true, false, target}))
                    self(self, node.id, level + 1);
            } else if (node.kind == StageKind::Artwork && project.sheet() &&
                       node.row < layers(project.sheet()->data(), node.bank).size()) {
                const auto lane = project.film_track(node.bank, node.row);
                const auto& members = films[lane];
                const auto fixed = std::ranges::any_of(members, [](auto d) { return d->stationary; });
                const CelDestination target{lane};
                if (add({"track/" + std::to_string(node.id),
                         node.title,
                         fixed ? tr("film.fixed") : std::to_string(members.size()),
                         Glyph::Timeline,
                         level,
                         true,
                         false,
                         target,
                         0,
                         {},
                         {},
                         !fixed}))
                    for (auto* d : members)
                        draw(draw, *d, target, level + 1);
            }
        }
        for (const auto* d : loose[parent])
            draw(draw, *d, {{}, parent}, level);
    };
    if (!project.sheet())
        for (const auto& d : project.drawings())
            if (!d.pinned && !d.loose_parent)
                draw(draw, d, {}, 1, true);
    visit(visit, 0, 1);
    if (const auto& paper = project.clip_paper())
        add({"paper", paper->name, tr("timeline.paperColor"), Glyph::File, 1, false, false, {}, 0, {}, {}, false});
    return rows;
}
}  // namespace

bool App::browsing_clip() const {
    return file_view.open && !file_view.standalone && !file_view.clip_directory && project.clip_file();
}

void App::import_cel(std::uint64_t serial, CelDestination to, fs::path file, std::shared_ptr<void> lease) {
    auto* state = session(serial);
    if (!state || !state->project.drawing_base() || !media::image_extension(file)) {
        message(tr("film.invalidDrop"));
        return;
    }
    auto& queue = state->cel_imports;
    queue.push_back({std::move(to), state->project.current_timeline(), std::move(file), std::move(lease)});
    message(tr("reference.loading"));
}

void App::poll_cel_imports() {
    auto poll = [this](ProjectSession& state) {
        auto& queue = state.cel_imports;
        auto& job = state.reading_cel;
        if (queue.empty())
            return;
        const auto& req = queue.front();
        auto& target = state.project;
        if (!job.valid()) {
            auto* base = target.drawing_base();
            if (!base) {
                queue.pop_front();
                state.file_view.status = tr("film.invalidDrop");
                return;
            }
            job =
                std::async(std::launch::async, [from = req.source, scope = req.access, page = *base,
                                                code = target.encoding()] { return read_cel_image(from, page, code); });
            return;
        }
        if (job.wait_for(0s) != std::future_status::ready || state.group_saving || state.work_job.valid())
            return;
        std::string info;
        try {
            auto film = job.get();
            if (req.timeline != target.current_timeline())
                throw std::invalid_argument("film.invalidDrop");
            std::vector<ImportedFilm> films;
            films.emplace_back(std::move(film));
            auto ids = target.add_unexposed(req.to.track, std::move(films), req.to.parent);
            const auto& d = target.drawing(ids.front());
            info = tr("film.unexposed") + " · " + (d.clip_name.empty() ? d.name : d.clip_name);
            if (&state == this) {
                liquid.pages.tracks.reset();
                invalidate_stage();
                request(d.id, false);
            }
        } catch (const std::exception& e) {
            info = tr("files.failed") + " · " + tr(e.what());
        }
        queue.pop_front();
        state.file_view.status = info;
        if (&state == this) {
            message(std::move(info));
            rebuild = true;
        } else
            state.last_notice = std::move(info);
    };
    poll(*this);
    for (auto& [_, state] : parked)
        poll(state);
}

bool App::accept_cel_drop(const ui::DroppedFile& drop) {
    using Phase = ui::DroppedFile::Phase;
    auto& s = scene();
    if (hover_cel_rows && s.contains(hover_cel_rows))
        s.invalidate(hover_cel_rows);
    hover_cel_rows = 0;
    cel_hover.reset();
    if (drop.phase == Phase::Leave || s.modal())
        return false;
    auto hit = s.hit(drop.position, drop.surface);
    while (hit && s.contains(hit) && !cel_targets.contains(hit))
        hit = s.get(hit).parent;
    if (!hit || !cel_targets.contains(hit))
        return false;
    auto target = cel_targets.at(hit)(drop.position);
    if (!target)
        return false;
    if (drop.phase == Phase::Hover) {
        close_deck();
        cel_hover = std::move(target);
        hover_cel_rows = hit;
        s.invalidate(hit);
    } else if (target->valid)
        import_cel(target->serial, std::move(target->to), path_of(drop.path), drop.temporary);
    else
        message(tr("film.fixedTrack"));
    return true;
}
void App::clip_workspace(Rect b) {
    auto rows = std::make_shared<const Entries>(
        clip_entries(project, file_view, project.sheet() ? stage_listing(true).tree : project.stage()));
    const auto serial = project_serial;
    const float w = b.w;
    const bool short_row = w < 485;
    const auto y = short_row ? 44.f : 5.f;
    const auto toolbar = y + 37;
    const auto selected = std::ranges::find(*rows, file_view.clip_item, &Entry::key);
    const auto& here = selected == rows->end() ? rows->front() : *selected;
    auto add = [this, serial](CelDestination target) {
        choose_image(PickContent::Images, [this, serial, target](fs::path file, auto lease, bool) {
            import_cel(serial, target, std::move(file), std::move(lease));
        });
    };
    const float button_width = std::min(151.f, w - 115);
    icon(ClipFolderSource, FileArea, {w - 40, y, 34, 32}, Glyph::Folder, tr("files.diskFolder"), [this] {
        file_view.clip_directory = true;
        browse_pane(false, browser_root());
        file_view.right = false;
        rebuild = true;
    });
    icon(ClipFolderExpand, FileArea, {w - 79, y, 34, 32}, Glyph::Up, tr("files.clipRoot"), [this] {
        file_view.clip_item.clear();
        file_view.clip_film = 0;
        file_view.clip_scroll = 0;
        file_view.clip_folds.erase("root");
        if (scene().contains(ClipFolderList))
            scene().set_vertical_scroll(ClipFolderList, 0, 0);
        rebuild = true;
    });
    button(
        FileChoose, FileArea, {w - 85 - button_width, y, button_width, 32}, tr("film.addUnexposed"),
        [add, target = here.destination] { add(target); }, false, here.accepts);
    label(ClipFolderTitle, FileArea, {11, toolbar, w - 22, 25}, tr("files.clipContent") + "  ·  " + here.title, 13);
    Rect viewport{7, toolbar + 29, w - 14, std::max(32.f, b.h - toolbar - 69)};
    put({ClipFolderList, FileArea, Kind::Group, viewport});
    const auto content = std::max(viewport.h, float(rows->size()) * line);
    scene().set_vertical_scroll(ClipFolderList, content, file_view.clip_scroll, line);
    Widget list{ClipFolderRows, ClipFolderList, Kind::Canvas, {0, 0, viewport.w - 14, content}};
    list.accessible_name = tr("files.clipContent");
    list.context_menu = true;
    auto index = [rows](Point p, Rect area) {
        if (!area.contains(p))
            return rows->size();
        return std::min(rows->size(), std::size_t((p.y - area.y) / line));
    };
    auto indentation = [](const Entry& row, float width) {
        return 8 + std::min(float(row.level) * 16.f, width * .33f);
    };
    list.paint = [this, rows, indentation](ui::Painter& p, Rect r) {
        const auto colors = ui::palette(scene().theme());
        p.box(r, colors.background, 7);
        const auto visible = scene().bounds(ClipFolderList);
        for (std::size_t i = std::size_t(std::max(0.f, (visible.y - r.y) / line)); i < rows->size(); ++i) {
            const auto& row = rows->at(i);
            Rect b{r.x + 1, r.y + float(i) * line + 1, r.w - 2, line - 2};
            if (b.y >= visible.y + visible.h)
                break;
            bool chosen = file_view.clip_item == row.key;
            if (chosen)
                p.box(b, colors.hover, 5, colors.accent, 1);
            else if (i & 1)
                p.box(b, colors.panel, 4);
            float x = b.x + indentation(row, r.w);
            if (row.branch)
                glyph(p, {x, b.y, 18, b.h}, row.open ? Glyph::Down : Glyph::Expand, colors.secondary, 13);
            x += 19;
            glyph(p, {x, b.y, 23, b.h}, row.icon,
                  row.tag      ? ui::Color::rgb(*row.tag)
                  : row.branch ? colors.accent
                               : colors.secondary,
                  17);
            if (row.tag)
                p.box({x - 3, b.y + 4, 3, b.h - 8}, ui::Color::rgb(*row.tag), 1.5);
            x += 27;
            const auto label_size = std::min(132.f, std::max(0.f, (b.w - 160) * .4f));
            p.text({x, b.y, std::max(1.f, b.x + b.w - x - label_size - 5), b.h}, row.title,
                   chosen ? colors.accent : colors.ink, 13);
            if (label_size > 25)
                p.text({b.x + b.w - label_size - 8, b.y, label_size, b.h}, row.detail, colors.secondary, 11,
                       ui::Align::Right);
        }
        if (cel_hover && hover_cel_rows == ClipFolderRows) {
            auto edge = cel_hover->valid ? colors.accent : ui::Color::rgb(0xe4544d);
            auto fill = edge;
            fill.a = .22f;
            p.box(cel_hover->area.inset(2), fill, 6, edge, 2);
        }
    };
    struct Click {
        std::optional<Point> down;
        bool twice{};
    };
    list.on_event = [this, rows, index, indentation, serial, add,
                     tap = std::make_shared<Click>()](auto& s, Id id, const ui::Event& event) {
        auto& [down, twice] = *tap;
        if (project_serial != serial)
            return;
        if (event.type == Input::Cancel || event.type == Input::Blur) {
            down.reset();
            return;
        }
        if (event.type == Input::Down) {
            down = event.position;
            twice = event.clicks >= 2;
            return;
        }
        if (event.type != Input::Up && event.type != Input::Context)
            return;
        if (event.type == Input::Up &&
            (!down || std::hypot(event.position.x - down->x, event.position.y - down->y) > 8))
            return;
        down.reset();
        const auto bounds = s.bounds(id);
        auto pos = index(event.position, bounds);
        if (pos >= rows->size())
            return;
        const auto& row = rows->at(pos);
        file_view.clip_item = row.key;
        file_view.clip_film = row.film;
        const auto open = [this, serial, row](CanvasTarget target) {
            if (project_serial != serial || !row.film)
                return;
            open_canvas({row.title, "project", {}, 0, row.film, {}, {}, serial}, target);
            if (row.layer && project_serial == serial && project.active_id() == row.film && project.editable()) {
                auto& data = project.active().document->data;
                if (*row.layer < data.layers.size()) {
                    const auto& layer = data.layers[*row.layer];
                    if (!layer.opaque && layer.current_plane >= 0 &&
                        std::size_t(layer.current_plane) < layer.planes.size() &&
                        !layer.planes[layer.current_plane].opaque) {
                        mask_target = 0;
                        select_art_plane(*row.layer, std::size_t(layer.current_plane));
                    }
                }
            }
        };
        if (event.type == Input::Context) {
            std::vector<ui::MenuItem> menu;
            if (row.film)
                canvas_menu(menu);
            menu.push_back({tr("film.addUnexposed"), "add", {}, row.accepts});
            s.context_menu(id, event.position, std::move(menu), [open, add, to = row.destination](auto cmd) {
                if (cmd == "add")
                    add(to);
                else if (cmd == "canvasMain" || cmd == "canvasFloat")
                    open(cmd == "canvasMain" ? CanvasTarget::Main : CanvasTarget::Floating);
            });
            s.invalidate(id);
            return;
        }
        const bool arrow = event.position.x < bounds.x + indentation(row, bounds.w) + 22;
        bool repeat = twice || event.clicks >= 2;
        if (event.device == ui::Device::Touch) {
            const auto now = Clock::now();
            const auto last = std::exchange(file_view.tap, FileView::Tap{false, path_of(row.key), event.position, now});
            repeat |= last && last->path == path_of(row.key) && now - last->time < 450ms &&
                      std::hypot(last->point.x - event.position.x, last->point.y - event.position.y) < 14;
        }
        if (row.branch && (arrow || !row.film || row.icon == Glyph::Folder)) {
            if (!file_view.clip_folds.erase(row.key))
                file_view.clip_folds.insert(row.key);
        } else if (repeat && row.film) {
            open(CanvasTarget::Main);
            return;
        }
        rebuild = true;
    };
    put(std::move(list));
    cel_targets[ClipFolderRows] = [this, rows, index, serial](Point p) -> std::optional<CelLanding> {
        const auto b = scene().bounds(ClipFolderRows);
        const auto i = index(p, b);
        const auto& row = rows->at(i < rows->size() ? i : 0);
        auto y = b.y + line * float(i);
        return CelLanding{row.destination, {b.x, y, b.w, line}, serial, row.accepts};
    };
    label(ClipFolderDetail, FileArea, {10, b.h - 36, w - 20, 32},
          file_view.status.empty() ? tr("files.clipHint") : file_view.status, 12);
}
}  // namespace retas::studio
