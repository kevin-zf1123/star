#include "app.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace retas::studio {
namespace {
using namespace std::chrono_literals;
using ui::Id;
using ui::Widget;
using ui::Kind;
using Box = ui::Rect;
constexpr Id pane = 27805;
using media::StageCatalog;
using media::StageLink;
using media::StagePage;

fs::path directory(const App& app) {
    return app.opts.settings.empty() ? fs::path{} : fs::absolute(app.opts.settings).parent_path();
}
fs::path target(const Project& p) {
    if (!p.packed() && !p.root().empty())
        return p.root();
    return p.source_path().empty() ? p.import_origin() : p.source_path();
}
StageCatalog load_sources(const fs::path& dir, const fs::path& project, std::optional<std::vector<StageLink>> links,
                          const std::array<std::string, 3>& suffixes) {
    auto catalog = StageCatalog::scan(links ? std::move(*links) : StageCatalog::read_links(dir, project), suffixes);
    if (links)
        StageCatalog::save_links(dir, project, catalog.links);
    return catalog;
}
std::string title_for(const media::StageFile& file, std::int64_t id) {
    auto title = utf8(file.access.file.filename());
    if (id) {
        auto layer = std::ranges::find(file.layers.items, id, &media::LayerItem::id);
        if (layer != file.layers.items.end())
            title += " · " + layer->name;
        title += " [" + std::to_string(id) + "]";
    }
    for (auto& c : title)
        if (c == '/' || c == '\\' || c == '\n' || c == '\r')
            c = '_';
    return title;
}
void select_book(VersionView& v, const media::StageFile& file) {
    v.role = file.role;
    v.layer_list = file.layers.timeline.empty();
    v.lane = v.layer = 0;
    for (std::size_t i = 0; i < file.layers.timeline.size(); ++i)
        if (file.layers.timeline[i].visible) {
            v.lane = i;
            break;
        }
    v.wanted.reset();
}
VersionSession::Import freeze(Id view, DrawingId owner, FilmStage role, std::string title, ui::Picture image) {
    if (!image)
        throw std::runtime_error("reference.unsupported");
    auto data = media::reference_pixels(*image);
    return {view, owner, role, std::move(title), std::make_shared<const Bytes>(encode_cel(data))};
}
}  // namespace
const VersionSession::Picture* VersionSession::find(StagePage page) const {
    auto found = std::ranges::find(cache, page, &Picture::page);
    return found == cache.end() ? nullptr : &*found;
}
void App::load_version_links(std::optional<std::vector<StageLink>> links) {
    if (revisions.indexing.valid())
        return;
    revisions.error.clear();
    revisions.initialized = true;
    revisions.source = target(project);
    revisions.indexing = std::async(std::launch::async, load_sources, directory(*this), revisions.source,
                                    std::move(links), preferences_.liquid.suffixes);
    rebuild = true;
}
void App::bind_pixels(Id view, DrawingId owner, FilmStage stage, std::string title, ui::Picture pixels) {
    if (!owner || revisions.inserting.valid() || !pixels)
        return;
    revisions.error.clear();
    revisions.inserting =
        std::async(std::launch::async, freeze, view, owner, stage, std::move(title), std::move(pixels));
    rebuild = true;
}
void App::import_version(Id view, DrawingId owner, FilmStage role, fs::path file) {
    if (!owner || revisions.inserting.valid())
        return;
    revisions.error.clear();
    revisions.inserting = std::async(std::launch::async, [owner, role, view, file = std::move(file)] {
        return freeze(view, owner, role, utf8(file.filename()), media::decode_image(file).picture);
    });
    rebuild = true;
}
void App::pick_versions(Id view, bool folder, bool bind) {
    if (dialog || revisions.inserting.valid() || revisions.indexing.valid())
        return;
    auto owner = revisions.views.at(view).owner;
    auto role = revisions.views.at(view).role;
    dialog = true;
    auto picked = [this, serial = project_serial, view, owner, role, bind](std::string text) {
        dialog = false;
        if (text.empty() || serial != project_serial || !panels.layout.panels.contains(view))
            return;
        auto file = path_of(text);
        if (bind)
            import_version(view, owner, role, std::move(file));
        else
            link_artwork(view, file);
    };
    if (folder)
        window->open_folder(std::move(picked));
    else
        window->open_file(std::move(picked));
}
void App::link_artwork(Id view, fs::path file, std::shared_ptr<void> lease) {
    if (!panels.layout.panels.contains(view) || file.empty())
        return;
    auto& v = revisions.views[view];
    v.sources = true;
    if (!revisions.initialized)
        load_version_links();
    if (revisions.indexing.valid()) {
        revisions.deferred = std::pair{view, file};
        revisions.deferred_token = std::move(lease);
        return;
    }
    auto links = revisions.catalog.links;
    revisions.error.clear();
    revisions.source = target(project);
    revisions.focus_source = file;
    revisions.indexing =
        std::async(std::launch::async,
                   [links = std::move(links), file = std::move(file), scope = std::move(lease), dir = directory(*this),
                    project = revisions.source, suffixes = preferences_.liquid.suffixes]() mutable {
                       file = fs::absolute(file).lexically_normal();
                       const auto type = fs::symlink_status(file);
                       if (!fs::is_directory(type) && !(fs::is_regular_file(type) && media::image_extension(file)))
                           throw std::invalid_argument("reference.unsupported");
                       if (scope) {
                           // A temporary Files provider URL cannot be reopened. Keep a
                           // private copy of the selected image, never of an arbitrary tree.
                           if (!fs::is_regular_file(type) || dir.empty())
                               throw std::runtime_error("versions.temporary");
                           auto location = dir / "References" / "Staged" / Production::new_id();
                           fs::create_directories(location);
                           auto stored = location / file.filename();
                           fs::copy_file(file, stored);
                           file = std::move(stored);
                       }
                       auto previous = std::ranges::find(links, file, &StageLink::file);
                       if (previous == links.end())
                           links.push_back({file, media::bookmark(file)});
                       else
                           previous->bookmark = media::bookmark(file);
                       return load_sources(dir, project, std::move(links), suffixes);
                   });
    rebuild = true;
}

void App::poll_versions(ProjectSession& session) {
    auto& state = session.revisions;
    if (!state.initialized && !state.inserting.valid())
        return;
    const bool foreground = &session == static_cast<ProjectSession*>(this);
    auto dirty = [&] {
        if (foreground)
            rebuild = true;
    };
    if (state.indexing.valid() && state.indexing.wait_for(0s) == std::future_status::ready) {
        try {
            state.catalog = state.indexing.get();
            ++state.epoch;
            state.cache.clear();
            auto& files = state.catalog.files;
            state.time_file = 0;
            state.time_lane = 0;
            state.time_frame = 0;
            if (!session.project.sheet()) {
                for (std::size_t i = 0; i < files.size(); ++i)
                    if (!files[i].layers.timeline.empty()) {
                        state.time_file = i;
                        if (files[i].role == FilmStage::Layout)
                            break;
                    }
                if (!files.empty()) {
                    const auto& book = files[state.time_file].layers;
                    for (std::size_t i = 0; i < book.timeline.size(); ++i)
                        if (book.timeline[i].visible) {
                            state.time_lane = i;
                            for (auto& key : book.timeline[i].holds)
                                if (key.image) {
                                    state.time_frame = key.first;
                                    break;
                                }
                            break;
                        }
                }
            }
            for (auto& [_, edit] : state.views) {
                edit.wanted.reset();
                if (files.empty())
                    continue;
                std::size_t selected = std::min(edit.file, files.size() - 1);
                if (state.focus_source || !state.loaded_epoch) {
                    bool found = false;
                    for (std::size_t i = 0; i < files.size(); ++i) {
                        auto& file = files[i];
                        if (state.focus_source && state.catalog.links.at(file.link).file != *state.focus_source)
                            continue;
                        if (!found || !file.layers.timeline.empty()) {
                            selected = i;
                            found = true;
                        }
                        if (!file.layers.timeline.empty())
                            break;
                    }
                    if (!found && state.focus_source)
                        selected = files.size() - 1;
                }
                if (!session.project.sheet() && !state.focus_source)
                    selected = state.time_file;
                edit.source = files[selected].link;
                edit.file = selected;
                select_book(edit, files[selected]);
                if (!session.project.sheet()) {
                    edit.frame = state.time_frame;
                    if (!edit.layer_list) {
                        state.time_file = edit.file;
                        state.time_lane = edit.lane;
                    }
                }
            }
            state.focus_source.reset();
        } catch (const std::exception& e) {
            state.error = e.what();
        }
        dirty();
    }
    if (state.inserting.valid() && state.inserting.wait_for(0s) == std::future_status::ready) {
        try {
            auto item = state.inserting.get();
            auto id = session.project.bind_image(item.owner, item.stage, std::move(item.title), std::move(item.bytes));
            session.autosave.check_edit = true;
            if (session.file_view.open)
                session.file_view.status = tr("versions.added");
            if (foreground) {
                if (panels.layout.panels.contains(item.view)) {
                    auto& v = state.views[item.view];
                    v.focus = item.owner;
                    select_version(item.view, id);
                }
                message(tr("versions.added"));
            }
        } catch (const std::exception& e) {
            state.error = e.what();
            if (session.file_view.open)
                session.file_view.status = tr(state.error);
            if (foreground)
                message(tr(state.error));
        }
        dirty();
    }
    if (state.loading.valid() && state.loading.wait_for(0s) == std::future_status::ready) {
        try {
            auto image = state.loading.get();
            if (state.epoch == state.loaded_epoch) {
                state.cache.push_front(std::move(image));
                std::size_t bytes = 0;
                for (auto& entry : state.cache)
                    if (entry.image)
                        bytes += entry.image->rgba.size();
                while (state.cache.size() > 1 && (bytes > (96u << 20) || state.cache.size() > 6)) {
                    if (state.cache.back().image)
                        bytes -= state.cache.back().image->rgba.size();
                    state.cache.pop_back();
                }
                dirty();
            }
        } catch (const std::exception& e) {
            state.error = e.what();
            dirty();
        }
    }
    if (!foreground || state.indexing.valid())
        return;
    if (state.deferred) {
        auto [view, file] = std::move(*state.deferred);
        state.deferred.reset();
        link_artwork(view, std::move(file), std::move(state.deferred_token));
        return;
    }
    if (state.loading.valid() || motion || home.visible)
        return;
    std::erase_if(state.views, [&](auto& entry) { return !panels.layout.panels.contains(entry.first); });
    for (auto& [view, edit] : state.views) {
        if (!edit.sources || !edit.wanted || state.find(*edit.wanted) ||
            edit.wanted->file >= state.catalog.files.size())
            continue;
        auto host = panels.control(view, 27844);
        if (!host || !scene().contains(*host))
            continue;
        auto page = *edit.wanted;
        auto access = state.catalog.files.at(page.file).access;
        state.loaded_epoch = state.epoch;
        state.loading = std::async(std::launch::async, [page, access = std::move(access)] {
            VersionSession::Picture result{page};
            try {
                result.image = StageCatalog::load(access, page.layer);
            } catch (const std::exception& e) {
                result.error = e.what();
            }
            return result;
        });
        break;
    }
}
void App::version_sources(Id view, Box area) {
    auto& state = revisions;
    auto& edit = state.views.at(view);
    auto& files = state.catalog.files;
    auto& links = state.catalog.links;
    const auto width = area.w;
    const bool active = !state.indexing.valid();
    const float half = (width - 4) * .5f;
    button(
        27830, pane, {0, 0, half, 30}, tr("versions.folder"), [this, view] { pick_versions(view, true, false); }, false,
        active);
    button(
        27831, pane, {half + 4, 0, half, 30}, tr("versions.linkFile"),
        [this, view] { pick_versions(view, false, false); }, false, active);
    float y = 35;
    if (!state.error.empty() || !active || links.empty()) {
        auto key = !state.error.empty() ? state.error : active ? "versions.sourceHelp" : "versions.scanning";
        label(27832, pane, {1, y, width - 2, 58}, tr(key), 12);
        y += 62;
    }
    if (!active || links.empty()) {
        scroll_panel(pane, y, 34);
        return;
    }
    if (edit.source >= links.size())
        edit.source = 0;
    std::vector<std::string> sources;
    for (const auto& link : links)
        sources.push_back(utf8(link.file.filename()));
    dropdown(27833, pane, {0, y, width - 68, 30}, std::move(sources), edit.source, [this, view](auto index) {
        auto& v = revisions.views[view];
        v.source = index;
        v.wanted.reset();
        v.confirm = false;
        auto& files = revisions.catalog.files;
        auto choice = std::ranges::find_if(
            files, [&](auto& file) { return file.link == index && !file.layers.timeline.empty(); });
        if (choice == files.end())
            choice = std::ranges::find(files, index, &media::StageFile::link);
        if (choice != files.end()) {
            v.file = std::size_t(choice - files.begin());
            select_book(v, *choice);
            if (!project.sheet() && !v.layer_list) {
                revisions.time_file = v.file;
                revisions.time_lane = v.lane;
            }
        }
        rebuild = true;
    });
    icon(
        27834, pane, {width - 66, y, 30, 30}, Glyph::Reset, tr("versions.rescan"),
        [this] { load_version_links(revisions.catalog.links); }, false, true, 16);
    icon(
        27835, pane, {width - 32, y, 31, 30}, Glyph::Remove, tr("versions.unlist"),
        [this, view] {
            auto links = revisions.catalog.links;
            auto index = revisions.views.at(view).source;
            if (index >= links.size())
                return;
            links.erase(links.begin() + index);
            load_version_links(std::move(links));
        },
        false, true, 16);
    y += 35;
    std::vector<std::size_t> ids;
    std::vector<std::string> names;
    std::size_t active_file = 0;
    for (std::size_t i = 0; i < files.size(); ++i)
        if (files[i].link == edit.source) {
            if (i == edit.file)
                active_file = ids.size();
            ids.push_back(i);
            auto& file = files[i];
            auto art = stage_title(file.role);
            names.push_back(art + " · " + file.title);
        }
    if (ids.empty()) {
        edit.wanted.reset();
        label(27836, pane, {0, y, width, 45}, tr("versions.unavailable"), 12);
        scroll_panel(pane, y + 48, 34);
        return;
    }
    if (edit.file != ids[active_file]) {
        edit.file = ids[active_file];
        select_book(edit, files[edit.file]);
    }
    auto& book = files[edit.file];
    auto& metadata = book.layers;
    auto select_file = [this, view](std::size_t next) {
        auto& v = revisions.views.at(view);
        auto& files = revisions.catalog.files;
        if (next >= files.size())
            return;
        auto& from = files.at(v.file).layers.timeline;
        auto label = v.lane < from.size() ? from[v.lane].name : "";
        v.file = next;
        auto& file = files[next];
        select_book(v, file);
        if (!label.empty())
            for (std::size_t j = 0; j < file.layers.timeline.size(); ++j)
                if (file.layers.timeline[j].name == label && file.layers.timeline[j].visible) {
                    v.lane = j;
                    break;
                }
        if (!project.sheet() && !v.layer_list) {
            revisions.time_file = v.file;
            revisions.time_lane = v.lane;
        }
        rebuild = true;
    };
    dropdown(
        27837, pane, {0, y, width, 30}, std::move(names), active_file,
        [select_file, ids](auto i) { select_file(ids.at(i)); }, true);
    y += 34;

    const auto total = metadata.frames;
    const bool timed = total && !metadata.timeline.empty() && !edit.layer_list;
    if (!metadata.timeline.empty()) {
        if (edit.lane >= metadata.timeline.size())
            edit.lane = 0;
        std::vector<std::string> tracks;
        for (const auto& lane : metadata.timeline)
            tracks.push_back(std::to_string(tracks.size() + 1) + "  " + lane.name +
                             (lane.visible ? "" : " · " + tr("versions.hidden")));
        dropdown(
            27838, pane, {0, y, width - 76, 29}, std::move(tracks), edit.lane,
            [this, view](auto i) {
                auto& v = revisions.views[view];
                v.layer_list = false;
                v.lane = i;
                if (!project.sheet()) {
                    revisions.time_file = v.file;
                    revisions.time_lane = v.lane;
                }
                rebuild = true;
            },
            true);
        button(
            27839, pane, {width - 72, y, 72, 29}, tr(timed ? "versions.timed" : "key_manager.layers"),
            [this, view] {
                auto& v = revisions.views[view];
                v.layer_list = !v.layer_list;
                rebuild = true;
            },
            timed);
        y += 33;
    }
    edit.wanted.reset();
    std::string caption;
    const bool has_sheet = project.sheet() != nullptr;
    std::size_t displayed = 0;
    if (timed) {
        const unsigned fps = metadata.fps;
        if (!has_sheet)
            edit.frame = state.time_frame;
        const auto clock = has_sheet && edit.follow ? std::uint64_t(motion ? motion_frame : frame) * fps /
                                                          std::max<int>(1, project.sheet()->data().general.fps)
                                                    : edit.frame;
        displayed = std::size_t(clock);
        const auto& line = metadata.timeline[edit.lane];
        edit.wanted = state.catalog.exposure(edit.file, edit.lane, displayed);
        const auto* current = displayed < total ? line.at(unsigned(displayed)) : nullptr;
        caption =
            std::to_string(displayed + 1) + " / " + std::to_string(total) + "  ·  " + std::to_string(fps) + " fps";
        if (current && !current->label.empty())
            caption += "  ·  " + line.name + " " + current->label;
        auto jump = [this, view, total, fps](std::size_t at) {
            auto& v = revisions.views[view];
            v.frame = std::min(at, std::size_t(total - 1));
            if (!project.sheet()) {
                revisions.time_file = v.file;
                revisions.time_lane = v.lane;
                revisions.time_frame = v.frame;
            }
            if (project.sheet() && v.follow && fps) {
                auto& g = project.sheet()->data().general;
                auto next = (v.frame * std::size_t(g.fps) + fps - 1) / fps;
                if (next < std::size_t(g.frame_count) && !motion)
                    seek(next);
                else
                    v.follow = false;
            }
            rebuild = true;
        };
        const auto pos = std::ranges::upper_bound(line.holds, displayed, {}, &media::TimedImage::first);
        auto previous = pos == line.holds.begin() ? pos : std::prev(pos);
        if (previous != line.holds.begin())
            --previous;
        auto prev = previous != line.holds.end() ? previous->first : 0u;
        auto next = pos != line.holds.end() ? pos->first : total;
        const auto end = has_sheet ? width - 68 : width;
        icon(
            27840, pane, {0, y, 28, 30}, Glyph::Back, tr("key_manager.previous_drawing"), [jump, prev] { jump(prev); },
            false, prev < displayed, 16);
        slider(27841, pane, {29, y, end - 59, 30}, 0, std::max(1u, total - 1),
               std::min<std::size_t>(displayed, total - 1), [jump](double f) { jump(std::size_t(std::round(f))); });
        icon(
            27842, pane, {end - 29, y, 28, 30}, Glyph::Forward, tr("key_manager.next_drawing"),
            [jump, next] { jump(next); }, false, next < total, 16);
        if (has_sheet)
            button(
                27843, pane, {end + 2, y, width - end - 2, 30}, tr("versions.follow"),
                [this, view, displayed] {
                    auto& v = revisions.views[view];
                    v.frame = displayed;
                    v.follow = !v.follow;
                    rebuild = true;
                },
                edit.follow);
        y += 32;
    } else {
        std::vector<std::string> picks{tr("versions.composite")};
        for (const auto& row : metadata.items)
            picks.push_back(std::string(std::min(8u, row.level) * 2, ' ') + row.name +
                            (row.visible ? "" : " · " + tr("versions.hidden")));
        if (edit.layer >= picks.size())
            edit.layer = 0;
        caption = picks[edit.layer];
        if (picks.size() > 1) {
            dropdown(
                27851, pane, {0, y, width, 29}, std::move(picks), edit.layer,
                [this, view](auto i) {
                    revisions.views[view].layer = i;
                    rebuild = true;
                },
                true);
            y += 33;
        }
        edit.wanted = StagePage{edit.file, edit.layer ? metadata.items[edit.layer - 1].id : 0};
    }
    auto* loaded = edit.wanted ? state.find(*edit.wanted) : nullptr;
    auto image = loaded ? loaded->image : ui::Picture{};
    const auto empty = loaded ? tr(loaded->error) : tr(edit.wanted ? "reference.loading" : "versions.blank");
    const auto depth = std::clamp(area.h - y - 71, 112.f, 460.f);
    Widget preview{27844, pane, Kind::Canvas, {0, y, width, depth}};
    preview.accessible_name = caption;
    preview.paint = [this, image, empty](auto& p, Box b) {
        auto c = ui::palette(scene().theme());
        p.box(b, c.background, 7, c.edge, 1);
        if (!image) {
            p.text(b.inset(6), empty, c.secondary, 12, ui::Align::Center);
            return;
        }
        auto rect = fit(b.inset(3), image->width, image->height);
        p.box(rect, ui::Color::rgb(0xffffff));
        p.image(rect, image);
    };
    preview.on_event = [this, view, ids, active_file, timed, select_file, from = ui::Point{}](auto&, Id,
                                                                                              const auto& e) mutable {
        if (e.type == ui::Input::Down) {
            from = e.position;
            return;
        }
        if (e.type != ui::Input::Up)
            return;
        auto dx = e.position.x - from.x, dy = e.position.y - from.y;
        if (std::max(std::abs(dx), std::abs(dy)) < 16)
            return;
        auto& v = revisions.views[view];
        auto& files = revisions.catalog.files;
        if (v.file >= files.size())
            return;
        auto& meta = files[v.file].layers;
        if (timed && v.lane < meta.timeline.size() && std::abs(dx) >= std::abs(dy)) {
            auto local = dx > 0 ? 27840 : 27842;
            if (auto button = panels.control(view, local);
                button && scene().contains(*button) && scene().get(*button).enabled) {
                auto invoke = scene().get(*button).on_event;
                if (invoke)
                    invoke(scene(), *button, ui::Event{ui::Input::Action});
            }
        } else {
            auto delta = (std::abs(dx) >= std::abs(dy) ? dx : dy) < 0 ? 1 : -1;
            for (long i = long(active_file) + delta; i >= 0 && i < long(ids.size()); i += delta)
                if (!timed || !files.at(ids.at(i)).layers.timeline.empty()) {
                    select_file(ids.at(i));
                    break;
                }
        }
    };
    put(std::move(preview));
    y += depth + 2;
    label(27845, pane, {1, y, width - 2, 23}, caption, 11, ui::Align::Center);
    y += 26;
    std::vector<std::string> roles;
    for (unsigned i = 0; i < film_stage_count; ++i)
        roles.push_back(stage_title(FilmStage(i)));
    dropdown(
        27846, pane, {0, y, half, 30}, std::move(roles), unsigned(edit.role),
        [this, view](auto i) { revisions.views[view].role = FilmStage(i); }, true);
    const auto title = image ? title_for(book, edit.wanted->layer) : std::string{};
    button(
        27847, pane, {half + 4, y, half, 30}, tr(state.inserting.valid() ? "versions.importing" : "versions.bindFrame"),
        [this, view, owner = edit.owner, title, image] {
            bind_pixels(view, owner, revisions.views.at(view).role, title, image);
        },
        false, edit.owner && image && !state.inserting.valid() && !motion, tr("versions.fileTip"));
    y += 35;
    if (!state.catalog.unavailable.empty()) {
        label(27849, pane, {0, y, width, 33}, tr("versions.unavailable") + " · " + state.catalog.unavailable.front(),
              11);
        y += 35;
    }
    label(27850, pane, {0, y, width, 45}, tr("versions.swipe"), 11);
    scroll_panel(pane, y + 48, 32);
}

void App::linked_timeline(Box area) {
    if (area.w < 120 || area.h < 55)
        return;
    auto& links = revisions;
    const auto panel = panels.building;
    if (!links.initialized && !project.source_path().empty())
        load_version_links();
    auto open = [this] {
        show_versions();
        auto version = panels.layout.liquid ? popup_view : panels.target(Panel::Versions);
        if (!version)
            return;
        auto& v = revisions.views[version];
        auto& state = revisions;
        v.sources = true;
        if (state.time_file < state.catalog.files.size()) {
            v.file = state.time_file;
            v.source = state.catalog.files[v.file].link;
            select_book(v, state.catalog.files[v.file]);
            v.lane = state.time_lane;
            v.frame = state.time_frame;
        }
        rebuild = true;
    };
    auto& all = links.catalog.files;
    if (links.indexing.valid() || links.time_file >= all.size() || all[links.time_file].layers.timeline.empty()) {
        if (project.can_add_timeline())
            button(210, PanelScroll, {5, 0, area.w - 10, 25},
                   tr((project.clip_file() ? "timing.addClip" : "timing.newPage")),
                   [this] { cut_page(CutPage::Timeline); });
        else
            label(210, PanelScroll, {7, 0, area.w - 14, 24},
                  tr(links.indexing.valid() ? "versions.scanning" : "timeline.no_timing_sheet_loaded"), 12);
        button(27862, PanelScroll, {5, 27, area.w - 10, 28}, tr("versions.openTiming"), open);
        return;
    }
    auto& book = all[links.time_file].layers;
    auto select = [this](std::size_t file, std::size_t lane, std::size_t frame) {
        auto& state = revisions;
        if (file >= state.catalog.files.size())
            return;
        auto& entry = state.catalog.files[file];
        if (lane >= entry.layers.timeline.size())
            return;
        state.time_file = file;
        state.time_lane = lane;
        state.time_frame = frame;
        for (auto& [_, v] : state.views)
            if (v.sources && v.follow) {
                v.file = file;
                v.source = entry.link;
                select_book(v, entry);
                v.lane = lane;
                v.frame = frame;
            }
        rebuild = true;
    };
    std::size_t selected = 0;
    std::vector<std::size_t> ids;
    std::vector<std::string> names;
    for (std::size_t i = 0; i < all.size(); ++i)
        if (!all[i].layers.timeline.empty()) {
            if (i == links.time_file)
                selected = ids.size();
            ids.push_back(i);
            names.push_back(stage_title(all[i].role) + " · " + all[i].title);
        }
    const float end = area.w > 330 ? 105 : 38;
    dropdown(
        27860, PanelScroll, {4, 2, area.w - end - 6, 28}, std::move(names), selected,
        [this, ids, select](auto index) {
            auto& s = revisions;
            auto& files = s.catalog.files;
            auto& source = files.at(s.time_file).layers.timeline;
            auto& other = files.at(ids.at(index)).layers.timeline;
            auto match = s.time_lane < source.size() ? source[s.time_lane].name : "";
            std::size_t lane = 0;
            for (std::size_t i = 0; i < other.size(); ++i)
                if (other[i].name == match) {
                    lane = i;
                    if (other[i].visible)
                        break;
                }
            select(ids.at(index), lane, s.time_frame);
        },
        true);
    if (end > 40)
        label(27861, PanelScroll, {area.w - end, 2, end - 34, 28},
              std::to_string(links.time_frame + 1) + " / " + std::to_string(book.frames), 12, ui::Align::Center);
    icon(27862, PanelScroll, {area.w - 33, 1, 30, 29}, Glyph::Link, tr("versions.openTiming"), open, false, true, 17);
    const auto width = std::min(area.w * .32f, 96.f);
    const auto y = 34.f;
    const auto view_height = std::max(22.f, area.h - y - 19.f);
    auto& v = panels.layout.panels.at(panel);
    auto& top = links.track_scroll[panel];
    const auto visible = std::max(1u, unsigned(view_height / 24));
    top = std::min(top, book.timeline.size() > visible ? book.timeline.size() - visible : 0);
    const auto span = std::min(book.frames, std::max(1u, unsigned((area.w - width) / 26.f)));
    const auto at = std::min<std::size_t>(links.time_frame, book.frames - 1);
    if (v.page > at || v.page + span <= at)
        v.page = at >= span / 2 ? at - span / 2 : 0;
    v.page = std::min(v.page, std::size_t(book.frames - span));
    const auto first = v.page;
    const float pitch = (area.w - width - 3) / span;
    auto file = links.time_file;
    Widget grid{27863, PanelScroll, Kind::Canvas, {1, y, area.w - 2, view_height}};
    grid.accepts_trackpad = true;
    grid.tip = tr("versions.readonly");
    grid.paint = [this, top, visible, width, pitch, span, first, file](auto& p, Box b) {
        if (file >= revisions.catalog.files.size())
            return;
        const auto& tracks = revisions.catalog.files[file].layers.timeline;
        auto c = ui::palette(scene().theme());
        auto clip = p.clipped(b);
        for (std::size_t row = top; row < tracks.size() && row < top + visible; ++row) {
            const auto& trk = tracks[row];
            const float y = b.y + 24 * (row - top);
            bool focus = row == revisions.time_lane;
            clip.box({b.x, y, width - 1, 23}, focus ? c.hover : c.elevated, 3);
            clip.text({b.x + 4, y, width - 5, 23}, std::to_string(row + 1) + " · " + trk.name,
                      trk.visible ? c.ink : c.secondary, 11);
            for (unsigned i = 0; i < span; ++i) {
                auto f = first + i;
                const auto* page = trk.at(unsigned(f));
                const auto active = f == revisions.time_frame;
                Box box{b.x + width + i * pitch, y, pitch - 1, 23};
                clip.box(box, active ? c.accent : page && page->image ? c.panel : c.background, 2);
                if (page && (f == page->first || active))
                    clip.text(box, page->image ? page->label : "×", active ? c.on_accent : c.ink, 11,
                              ui::Align::Center);
                else if (page && page->image)
                    clip.line({box.x + box.w * .3f, box.y + 11}, {box.x + box.w * .7f, box.y + 11}, c.secondary, 1);
            }
        }
    };
    grid.on_event = [this, panel, select, open, file, width, pitch, span, first, visible, top](auto& s, Id id,
                                                                                               const ui::Event& ev) {
        if (file >= revisions.catalog.files.size() || !s.contains(id))
            return;
        const auto count = revisions.catalog.files[file].layers.timeline.size();
        if (!count)
            return;
        if (ev.type == ui::Input::Pan || ev.type == ui::Input::Wheel) {
            auto& sc = revisions.track_scroll[panel];
            if (ev.wheel.y)
                sc = std::size_t(
                    std::clamp(long(sc) + (ev.wheel.y > 0 ? -1 : 1), 0L, std::max(0L, long(count) - long(visible))));
            rebuild = true;
            return;
        }
        if (ev.type != ui::Input::Up)
            return;
        auto r = s.bounds(id);
        if (!r.contains(ev.position))
            return;
        auto row = std::min(count - 1, top + std::size_t((ev.position.y - r.y) / 24));
        auto f = ev.position.x < r.x + width
                     ? revisions.time_frame
                     : first + std::min<std::size_t>(span - 1, std::size_t((ev.position.x - r.x - width) / pitch));
        select(file, row, f);
        if (std::ranges::none_of(revisions.views, [this](auto& item) {
                return item.second.sources && panels.control(item.first, 27844).has_value();
            }))
            open();
    };
    put(std::move(grid));
    slider(27864, PanelScroll, {5, area.h - 19, area.w - 10, 18}, 0, std::max(1u, book.frames - 1), at,
           [this, file, select](double value) { select(file, revisions.time_lane, std::size_t(std::lround(value))); });
}
}  // namespace retas::studio
