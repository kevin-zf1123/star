#include "retas/cel_folder.hpp"
#include "app.hpp"
#include "../project/labels.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio {
namespace {
using ui::Point;
using ui::Rect;
enum class FilmTab { Layout, Key, Animation, Background, Reference };
constexpr std::array<const char*, 5> tab_names{"lo", "key", "inbetween", "bg", "ref"};
constexpr std::array<const char*, 5> titles{"film.lo", "film.key", "film.inbetween", "film.bg", "film.ref"};
FilmTab category(const Drawing& d) {
    auto folder = d.document->path.parent_path();
    for (const auto& name : {utf8(folder.filename()), utf8(folder.parent_path().filename()), d.track}) {
        auto label = ascii_lower(name);
        if (label == "layout" || label == "-lo" || label == "lo" || label == "レイアウト")
            return FilmTab::Layout;
        if (label == "bg" || label == "-bg" || label == "背景")
            return FilmTab::Background;
    }
    if (d.pinned || (!d.bank && d.reference_only))
        return FilmTab::Reference;
    return d.bank == ScoreBank::Primary ? FilmTab::Key : FilmTab::Animation;
}
struct Lane {
    std::string key, title, bank;
    std::vector<DrawingId> ids;
};
struct FilmGrid {
    bool vertical{};
    float length{}, cross{}, lane{}, step{}, header{}, bar{14}, rail{};
    std::size_t visible{};
    FilmGrid(Rect b, bool portrait, std::size_t count, float scale) : vertical(portrait) {
        length = vertical ? b.h : b.w;
        cross = vertical ? b.w : b.h;
        visible = std::min(count, std::max<std::size_t>(1, std::size_t(cross / ((vertical ? 94 : 78) * scale))));
        rail = count > visible ? 14 : 0;
        lane = std::min((vertical ? 132.f : 112.f) * scale, cross / visible);
        header = vertical ? 37 : std::min(66.f, length * .23f);
        step = vertical ? 80.f * scale : std::min(94.f * scale, length - header - rail);
    }
    Rect rect(Rect host, float u, float v, float width, float height) const {
        return vertical ? Rect{host.x + v, host.y + u, height, width} : Rect{host.x + u, host.y + v, width, height};
    }
    Point local(Point p, Rect host) const {
        return vertical ? Point{p.y - host.y, p.x - host.x} : Point{p.x - host.x, p.y - host.y};
    }
    float room() const { return length - header - rail; }
    double maximum(const Lane& row) const { return std::max(0., double(row.ids.size()) - room() / step); }
    float thumb(const Lane& row) const {
        return std::min(room(), std::max(24.f, room() * room() / (row.ids.size() * step)));
    }
    float track_thumb(std::size_t count) const {
        return std::min(cross, std::max(18.f, float(cross * visible / count)));
    }
};
Rect film_check(Rect box) {
    const auto side = std::min({24.f, box.w * .42f, box.h});
    if (side < 10)
        return {};
    return {box.x + box.w - side, box.y, side, side};
}
struct FilmDrag {
    enum Type { None, Content, Slider, Tracks, Header } type{None};
    Point start{};
    std::size_t page{}, row{};
    double offset{}, grab{};
    bool moved{}, multiple{}, completion{};
    DrawingId drawing{};
};
}  // namespace
void App::film(Rect b) {
    const auto view = panels.building;
    auto& state = panels.layout.panels.at(view);
    if (project.drawings().empty() || b.w < 54 || b.h < 40 || (state.vertical ? b.h : b.w) < 100)
        return;
    const auto active_film = version_owner() ? version_owner() : project.active_id();
    std::array<std::vector<const Drawing*>, tab_names.size()> grouped;
    std::size_t current = std::size_t(FilmTab::Animation);
    for (const auto& drawing : project.drawings()) {
        const auto category_id = std::size_t(category(drawing));
        grouped[category_id].push_back(&drawing);
        if (drawing.id == active_film)
            current = category_id;
    }
    const auto found = std::ranges::find(tab_names, state.film_category);
    if (found != tab_names.end() && !grouped[found - tab_names.begin()].empty())
        current = found - tab_names.begin();
    if (grouped[current].empty())
        current = std::ranges::find_if(grouped, [](const auto& group) { return !group.empty(); }) - grouped.begin();
    const auto active = std::string(tab_names[current]);
    const auto tabs = tab_names.size() - grouped.back().empty();
    const bool tasks = current == std::size_t(FilmTab::Animation) && project.production() && project.sheet();
    if (b.h >= 64) {
        const bool second = tasks && b.w < 208 && b.h >= 148;
        float tab_space = b.w;
        if (tasks && (second || b.w >= 112)) {
            std::size_t selected = 0;
            bool all = true;
            for (auto id : selection)
                if (const auto* task = film_completion(id)) {
                    ++selected;
                    all &= task->complete;
                }
            const float width = second ? b.w : std::min(b.w - 58, selected ? 151.f : 58.f);
            const float top = second ? 26 : 0;
            const float x = b.w - width;
            const float toggle = selected ? std::min(56.f, width * .42f) : width;
            const auto short_button = toggle < 44;
            auto multiple = [this] {
                film_multiple = !film_multiple;
                if (!film_multiple)
                    selection.clear();
                rebuild = true;
            };
            if (short_button)
                icon(FilmMultiple, PanelScroll, {x, top, toggle - 2, 24}, Glyph::SelectLine, tr("film.multi"), multiple,
                     film_multiple, true, 15);
            else
                button(FilmMultiple, PanelScroll, {x, top, toggle - 2, 24}, tr("film.multi"), multiple, film_multiple,
                       true, tr("film.multi_tip"));
            if (selected) {
                Rect rect{x + toggle, top, width - toggle - 2, 24};
                auto apply = [this] { mark_films(selection); };
                const auto title = tr(all ? "film.uncheck" : "film.check") + " " + std::to_string(selected);
                if (rect.w >= 64)
                    button(FilmCompletion, PanelScroll, rect, title, apply, all, !motion && !work_job.valid(),
                           tr("film.bulk_tip"));
                else
                    icon(FilmCompletion, PanelScroll, rect, Glyph::Check, title, apply, all,
                         !motion && !work_job.valid(), 15);
            }
            if (!second)
                tab_space -= width;
        }
        if (panels.layout.liquid && view != popup_view && tab_space >= 70) {
            tab_space -= 29;
            icon(
                PanelOrientation, PanelScroll, {tab_space, 0, 27, 24}, Glyph::Orientation,
                tr(state.vertical ? "panel_menu.horizontal" : "panel_menu.vertical"),
                [this, view] { rotate_floating_panel(view); }, false, true, 17);
        }
        if (tab_space >= 71) {
            tab_space -= 28;
            icon(
                FilmSizeMenu, PanelScroll, {tab_space, 0, 26, 24}, Glyph::ReelSize, tr("display.filmSize"),
                [this, view] {
                    auto id = panels.control(view, FilmSizeMenu).value();
                    auto box = scene().bounds(id);
                    std::vector<ui::MenuItem> sizes;
                    for (auto n : {60u, 80u, 100u, 125u, 150u, 200u, 240u})
                        sizes.push_back(
                            {std::to_string(n) + "%", std::to_string(n), {}, true, appearance.film_size == n});
                    sizes.push_back({tr("display.contentOnly"), "crop", {}, true, appearance.crop_film});
                    scene().context_menu(id, {box.x, box.y + box.h}, std::move(sizes), [this](std::string_view value) {
                        if (value == "crop")
                            appearance.crop_film = !appearance.crop_film;
                        else
                            appearance.film_size = unsigned(std::stoul(std::string(value)));
                        if (!opts.settings.empty() && !settings_error && !environment_edit && !temporary_environment)
                            save_display_preferences();
                        rebuild = true;
                    });
                },
                false, true, 14);
        }
        if (tab_space >= 89) {
            tab_space -= 29;
            icon(
                27801, PanelScroll, {tab_space, 0, 27, 24}, Glyph::VersionTree, tr("versions.title"),
                [this] { show_versions(); }, false, !motion, 16);
        }
        if (tab_space / tabs >= 46) {
            const float width = (tab_space - 8) / tabs;
            for (std::size_t i = 0; i < tabs; ++i)
                button(
                    18620 + i, PanelScroll, {4 + width * i, 0, width - 3, 24}, tr(titles[i]),
                    [this, view, i] {
                        auto& v = panels.layout.panels.at(view);
                        v.film_category = tab_names[i];
                        v.manual_page = true;
                        rebuild = true;
                    },
                    i == current, !grouped[i].empty(), std::to_string(grouped[i].size()) + tr("previews.drawings"));
        } else {
            std::vector<std::string> names;
            std::vector<std::size_t> items;
            for (std::size_t i = 0; i < tabs; ++i)
                if (!grouped[i].empty()) {
                    names.push_back(tr(titles[i]));
                    items.push_back(i);
                }
            auto index = std::size_t(std::ranges::find(items, current) - items.begin());
            dropdown(18625, PanelScroll, {3, 0, tab_space - 6, 25}, std::move(names), index,
                     [this, view, items](auto n) {
                         auto& v = panels.layout.panels.at(view);
                         v.film_category = tab_names[items.at(n)];
                         v.manual_page = true;
                         rebuild = true;
                     });
        }
        b.y += second ? 52 : 26;
        b.h -= second ? 52 : 26;
    }
    if (b.h < 38 || (state.vertical && b.h < 75))
        return;
    state.track_page = state.film_pages[active];
    if ((state.vertical ? b.h : b.w) >= 158) {
        auto prev = state.vertical ? Rect{0, b.y, b.w, 24} : Rect{0, b.y, 24, b.h};
        auto next = state.vertical ? Rect{0, b.y + b.h - 24, b.w, 24} : Rect{b.w - 24, b.y, 24, b.h};
        icon(201, PanelScroll, prev, state.vertical ? Glyph::Up : Glyph::Back, tr("key_manager.previous_drawing"),
             [this] { step(-1); });
        icon(202, PanelScroll, next, state.vertical ? Glyph::Down : Glyph::Forward, tr("key_manager.next_drawing"),
             [this] { step(1); });
        if (state.vertical) {
            b.y += 26;
            b.h -= 52;
        } else {
            b.x += 26;
            b.w -= 52;
        }
    }
    auto lanes = std::make_shared<std::vector<Lane>>();
    std::map<std::pair<std::optional<ScoreBank>, std::string>, std::size_t> index;
    for (const auto* drawing : grouped[current]) {
        const auto& d = *drawing;
        auto [it, inserted] = index.try_emplace({d.bank, d.track}, lanes->size());
        if (inserted) {
            const auto code = d.bank ? (*d.bank == ScoreBank::Derived ? "D/" : "K/") : "-/";
            auto name =
                d.bank ? tr(*d.bank == ScoreBank::Derived ? "sheet_panels.ib" : "sheet_panels.key") : std::string{};
            if (auto role = project.track_stage(d))
                name = stage_title(*role);
            lanes->push_back({code + d.track, d.track, name, {}});
        }
        lanes->at(it->second).ids.push_back(d.id);
    }
    if (project.sheet()) {
        std::map<std::string, std::size_t> rank;
        for (auto group : {bank, bank == ScoreBank::Derived ? ScoreBank::Primary : ScoreBank::Derived})
            for (const auto& row : layers(project.sheet()->data(), group))
                rank.try_emplace(std::string(group == ScoreBank::Derived ? "D/" : "K/") +
                                     decode_native_preference_text(row.name, project.encoding()),
                                 rank.size());
        std::ranges::stable_sort(*lanes, {},
                                 [&](const Lane& l) { return rank.contains(l.key) ? rank.at(l.key) : rank.size(); });
    }
    FilmGrid grid(b, state.vertical, lanes->size(), appearance.film_size / 100.f);
    const auto max_page = lanes->size() - grid.visible;
    state.track_page = std::min(state.track_page, max_page);
    state.visible_tracks = grid.visible;
    for (std::size_t n = 0; n < lanes->size(); ++n) {
        const auto& row = lanes->at(n);
        auto& offset = state.film_offsets[row.key];
        offset = std::clamp(offset, 0., grid.maximum(row));
        if (state.manual_page || project.blank())
            continue;
        auto it = std::ranges::find(row.ids, active_film);
        if (it == row.ids.end())
            continue;
        const double selected = it - row.ids.begin();
        if (selected < offset)
            offset = selected;
        else if (selected + 1 > offset + grid.room() / grid.step)
            offset = std::clamp(selected + 1 - grid.room() / grid.step, 0., grid.maximum(row));
        if (n < state.track_page)
            state.track_page = n;
        if (n >= state.track_page + grid.visible)
            state.track_page = n + 1 - grid.visible;
    }
    state.film_pages[active] = state.track_page;
    ui::Widget strip{ThumbStart, PanelScroll, ui::Kind::Canvas, b};
    strip.accepts_trackpad = true;
    strip.context_menu = true;
    strip.accessible_name = tr("workspace.filmstrip");
    strip.tip = tr(tasks ? "film.check_tip" : "film.browse");
    strip.paint = [this, view, grid, lanes, tasks, active_film](ui::Painter& p, Rect r) {
        const auto& state = panels.layout.panels.at(view);
        const auto c = ui::palette(scene().theme());
        const auto refs = project.references();
        for (std::size_t k = 0; k < grid.visible; ++k) {
            const auto& row = lanes->at(state.track_page + k);
            const double offset = state.film_offsets.at(row.key);
            float v = k * grid.lane;
            const auto body = grid.rect(r, grid.header, v, grid.room(), grid.lane - grid.bar);
            const auto header = grid.rect(r, 1, v + 1, grid.header - 3, grid.lane - grid.bar - 2);
            const bool active = !project.blank() && std::ranges::find(row.ids, active_film) != row.ids.end();
            p.box(header, active ? c.hover : c.background, 5);
            auto h = p.clipped(header);
            auto mid = header.y + header.h * .5f;
            h.text({header.x, mid - (row.bank.empty() ? 9.f : 17.f), header.w, 19}, row.title,
                   active ? c.accent : c.ink, 12, ui::Align::Center);
            if (!row.bank.empty())
                h.text({header.x, mid + 1, header.w, 15}, row.bank, c.secondary, 10, ui::Align::Center);
            const auto max = grid.maximum(row);
            const auto thumb = grid.thumb(row);
            const auto scroll = max ? float(offset / max) * (grid.room() - thumb) : 0.f;
            const auto y = v + grid.lane - grid.bar;
            p.box(grid.rect(r, grid.header, y + 5, grid.room(), 4), c.edge, 2);
            p.box(grid.rect(r, grid.header + scroll, y + 3, thumb, 8), max ? (active ? c.accent : c.secondary) : c.edge,
                  4);
            auto draw = p.clipped(body);
            for (std::size_t i = std::size_t(offset); i < row.ids.size(); ++i) {
                const auto x = grid.header + float(i - offset) * grid.step;
                if (x >= grid.length - grid.rail)
                    break;
                const auto box = grid.rect(r, x, v, grid.step, grid.lane - grid.bar).inset(2);
                auto id = row.ids[i];
                auto& d = project.drawing(id);
                const bool selected = std::ranges::find(selection, id) != selection.end();
                const bool current = !project.blank() && active_film == id;
                draw.box(box, selected ? c.hover : c.background, 5, current || selected ? c.accent : c.edge,
                         current ? 2 : 1);
                if (auto pic = preview_hint(id, appearance.crop_film,
                                            unsigned(std::max(1.f, std::max(box.w - 8, box.h - 21) * draw.scale())));
                    pic && box.h > 22 && box.w > 10) {
                    const auto scale = std::min((box.w - 8) / pic->width, (box.h - 21) / pic->height);
                    const auto width = scale * pic->width, height = scale * pic->height;
                    draw.image({box.x + (box.w - width) * .5f, box.y + 3, width, height}, pic);
                }
                auto name = (d.document->modified() ? "• " : "") + utf8(path_of(d.name).stem());
                if (!d.pinned && !d.number.empty() && (d.number != cel_folder_number(d.name, {65001})))
                    name = d.number + " · " + name;
                if (d.pinned)
                    name = "v" + std::to_string(d.pinned->revision) + (d.available ? " ↑ " : "  ") + name;
                auto cell = draw.clipped(box);
                cell.text({box.x + 2, box.y + box.h - 18, box.w - 4, 16}, name, current ? c.accent : c.ink, 11,
                          ui::Align::Center);
                if (tasks)
                    if (const auto* task = film_completion(id)) {
                        const auto hit = film_check(box);
                        if (!hit.empty()) {
                            const auto mark = hit.inset(std::min(3.f, hit.w * .12f));
                            const auto checked =
                                ui::Color::rgb(scene().theme() == ui::Theme::Dark ? 0x65e1ad : 0x087c56);
                            cell.box(mark, task->complete ? checked : c.background, 4,
                                     task->complete ? checked : c.secondary, 1.25f);
                            if (task->complete)
                                glyph(cell, mark, Glyph::Check,
                                      scene().theme() == ui::Theme::Dark ? ui::Color::rgb(0x122b23)
                                                                         : ui::Color::rgb(0xffffff),
                                      13);
                        }
                    }
                if (std::ranges::find(refs, id, &Reference::id) != refs.end())
                    glyph(cell, {box.x + 3, box.y + 2, 16, 16}, Glyph::Bulb, ui::Color::rgb(0xffc637), 15);
            }
        }
        if (grid.rail) {
            const float thumb = grid.track_thumb(lanes->size());
            const float off = (grid.cross - thumb) * state.track_page / (lanes->size() - grid.visible);
            p.box(grid.rect(r, grid.length - 9, 0, 4, grid.cross), c.edge, 2);
            p.box(grid.rect(r, grid.length - 11, off, 8, thumb), c.secondary, 4);
        }
    };
    strip.on_event = [this, view, grid, lanes, max_page, active, tasks,
                      drag = std::make_shared<FilmDrag>()](auto& s, ui::Id id, const ui::Event& e) {
        using enum ui::Input;
        if (e.type == Cancel || e.type == Blur) {
            clear_film_drop();
            *drag = {};
            return;
        }
        if (e.type != Down && e.type != Move && e.type != Up && e.type != Wheel && e.type != Pan && e.type != Context)
            return;
        auto& state = panels.layout.panels.at(view);
        auto pt = grid.local(e.position, s.bounds(id));
        auto under =
            state.track_page + std::size_t(std::clamp(std::floor(pt.y / grid.lane), 0.f, float(grid.visible - 1)));
        if (e.type == Context) {
            *drag = {};
            clear_film_drop();
            if (pt.x < grid.header && under < lanes->size() && !lanes->at(under).ids.empty()) {
                const auto& d = project.drawing(lanes->at(under).ids.front());
                if (!d.pinned)
                    assign_track_role({d.bank, d.track});
                return;
            }
            if (pt.x < grid.header || pt.x >= grid.length - grid.rail ||
                std::fmod(pt.y, grid.lane) >= grid.lane - grid.bar)
                return;
            const auto& row = lanes->at(under);
            auto i = std::size_t(std::floor(state.film_offsets.at(row.key) + (pt.x - grid.header) / grid.step));
            if (i >= row.ids.size())
                return;
            const auto picked = row.ids[i];
            const auto& drawing = project.drawing(picked);
            std::vector<ui::MenuItem> menu{
                {drawing.name + "  ·  " + drawing.number, "", {}, false},
                {tr("versions.title"), "versions", {}, !drawing.pinned && !motion},
                {tr("versions.useAs"), "version", {}, !drawing.pinned && !motion && !revisions.inserting.valid()},
                {tr("roles.assign"), "trackRole", {}, !drawing.pinned && !motion},
                {tr("files.edit_number"), "edit", {}, ProjectFiles::can_number(project, drawing) && !motion},
                {tr("files.show_parent"),
                 "locate",
                 {},
                 !drawing.pinned && !drawing.document->path.empty() && file_mode_available()}};
            s.context_menu(
                id, e.position, std::move(menu), [this, picked, serial = project_serial](std::string_view action) {
                    if (project_serial != serial)
                        return;
                    if (action == "versions")
                        show_versions(picked);
                    else if (action == "version")
                        assign_version_from(picked);
                    else if (action == "trackRole") {
                        const auto& d = project.drawing(picked);
                        assign_track_role({d.bank, d.track});
                    } else if (action == "edit")
                        edit_film_number(picked);
                    else if (action == "locate") {
                        auto relative = project.drawing(picked).document->path.lexically_relative(project.root());
                        if (relative.empty() || *relative.begin() == "..")
                            return;
                        show_files();
                        browse_folder(relative.parent_path());
                        file_view.current().selected = relative.filename();
                    }
                });
            return;
        }
        auto page = [&](double at) {
            state.track_page = std::size_t(std::clamp(std::round(at), 0., double(max_page)));
            state.film_pages[active] = state.track_page;
            state.manual_page = true;
            s.invalidate(id);
        };
        auto browse = [&](std::size_t n, double at) {
            const auto& lane = lanes->at(n);
            state.film_offsets.at(lane.key) = std::clamp(at, 0., grid.maximum(lane));
            state.manual_page = true;
            s.invalidate(id);
        };
        if (e.type == Wheel || e.type == Pan) {
            const auto& lane = lanes->at(under);
            // A pan moves the content. A positive SDL wheel X scrolls the viewport right.
            const auto dx = e.type == Pan ? e.wheel.x : -e.wheel.x;
            const double d = e.type == Pan ? (grid.vertical ? e.wheel.y : dx) / grid.step : (dx ? dx : e.wheel.y);
            if (pt.x < grid.header || pt.x >= grid.length - grid.rail ||
                (surface_modifiers(e.modifiers) & keys.track_scroll_mask))
                page(double(state.track_page) - (e.wheel.y ? e.wheel.y : dx));
            else
                browse(under, state.film_offsets.at(lane.key) - d);
            return;
        }
        if (e.type == Down) {
            *drag = {};
            drag->start = pt;
            drag->row = under;
            drag->page = state.track_page;
            const auto& row = lanes->at(under);
            drag->offset = state.film_offsets.at(row.key);
            drag->multiple = (tasks && film_multiple) || bool(surface_modifiers(e.modifiers) & keys.select_mask);
            if (pt.x >= grid.length - grid.rail && grid.rail) {
                drag->type = FilmDrag::Tracks;
                auto len = grid.track_thumb(lanes->size());
                double grab = pt.y - (grid.cross - len) * drag->page / max_page;
                drag->grab = grab >= 0 && grab < len ? grab : len * .5;
            } else if (pt.x < grid.header)
                drag->type = FilmDrag::Header;
            else if (std::fmod(pt.y, grid.lane) >= grid.lane - grid.bar) {
                drag->type = FilmDrag::Slider;
                const auto len = grid.thumb(row);
                double start = grid.maximum(row) ? drag->offset / grid.maximum(row) * (grid.room() - len) : 0.;
                double grab = pt.x - grid.header - start;
                drag->grab = grab >= 0 && grab < len ? grab : len * .5;
            } else {
                drag->type = FilmDrag::Content;
                const auto index = std::size_t(std::floor(drag->offset + (pt.x - grid.header) / grid.step));
                if (index < row.ids.size()) {
                    drag->drawing = row.ids[index];
                    auto box = grid.rect(s.bounds(id), grid.header + float(index - drag->offset) * grid.step,
                                         float(under - state.track_page) * grid.lane, grid.step, grid.lane - grid.bar)
                                   .inset(2);
                    drag->completion = tasks && film_check(box).contains(e.position) && film_completion(drag->drawing);
                }
            }
        }
        if (drag->type == FilmDrag::None)
            return;
        const auto& row = lanes->at(drag->row);
        const float dx = pt.x - drag->start.x, dy = pt.y - drag->start.y;
        if (!drag->moved && std::hypot(dx, dy) > ui::drag_threshold(e.device)) {
            drag->moved = true;
            if (e.device == ui::Device::Touch)
                s.cancel_context_press();
        }
        if (drag->type == FilmDrag::Slider) {
            const double length = grid.room() - grid.thumb(row);
            if (length > 0)
                browse(drag->row, (pt.x - grid.header - drag->grab) * grid.maximum(row) / length);
        } else if (drag->type == FilmDrag::Tracks) {
            page((pt.y - drag->grab) * max_page / std::max(1.f, grid.cross - grid.track_thumb(lanes->size())));
        } else if (drag->moved && drag->type == FilmDrag::Content && drag->drawing && !drag->completion &&
                   (e.device != ui::Device::Touch || film_drop || !s.bounds(id).contains(e.position))) {
            move_film(drag->drawing, e, e.type == Up);
        } else if (drag->moved) {
            if (drag->type == FilmDrag::Header || std::abs(dy) > std::abs(dx))
                page(double(drag->page) - dy / grid.lane);
            else
                browse(drag->row, drag->offset - dx / grid.step);
        } else if (e.type == Up && drag->type == FilmDrag::Content && pt.x >= grid.header &&
                   pt.x < grid.length - grid.rail) {
            auto i = std::size_t(std::floor(drag->offset + (pt.x - grid.header) / grid.step));
            if (i < row.ids.size()) {
                const auto picked = row.ids[i];
                if (e.clicks >= 2 && !drag->completion && !project.drawing(picked).pinned) {
                    edit_film_number(picked);
                    *drag = {};
                    return;
                }
                if (drag->completion && picked == drag->drawing) {
                    if (std::ranges::find(selection, picked) != selection.end())
                        mark_films(selection);
                    else
                        mark_films(std::array{picked});
                } else if (drag->multiple) {
                    if (!std::erase(selection, picked))
                        selection.push_back(picked);
                    redraw(Film);
                    if (tasks)
                        rebuild = true;
                } else {
                    selection.clear();
                    activate(picked);
                }
            }
        }
        if (e.type == Up)
            *drag = {};
    };
    put(std::move(strip));
}
}  // namespace retas::studio
