#include "app.hpp"
#include "display_source.hpp"
#include "subview_navigation.hpp"
#include "retas/native_preference_host.hpp"
#include <algorithm>
#include <cmath>
namespace retas::studio {
namespace {
using ui::Align;
using ui::Id;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
using Source = SubviewMode;
namespace nav = subview_navigation;
struct ViewDrag {
    Tool tool{};
    ui::Point start{};
    PagePose pose;
    bool down{}, out{}, moved{}, twice{};
};
Box image_area(Box r, const PanelView& v, const ui::Picture& pic) {
    auto b = fit(r.inset(3), pic->width, pic->height);
    b.x += v.pan.x + float((1. - v.zoom) * b.w * .5);
    b.y += v.pan.y + float((1. - v.zoom) * b.h * .5);
    b.w *= v.zoom;
    b.h *= v.zoom;
    return b;
}
void transparency_grid(ui::Painter& p, Box bounds, const ui::Affine& transform, Box viewport) {
    if (bounds.empty())
        return;
    // The original RGBA stays available for sampling, even when dark line
    // art is isolated on a dark workspace.
    // Project the viewport back into the paper. A 64x zoom should still
    // submit only the visible tiles, even on a rotated or mirrored page.
    const ui::Point corners[] = {{viewport.x, viewport.y},
                                 {viewport.x + viewport.w, viewport.y},
                                 {viewport.x, viewport.y + viewport.h},
                                 {viewport.x + viewport.w, viewport.y + viewport.h}};
    auto low = transform.unmap(corners[0]), high = low;
    for (auto corner : corners) {
        auto local = transform.unmap(corner);
        low.x = std::min(low.x, local.x);
        low.y = std::min(low.y, local.y);
        high.x = std::max(high.x, local.x);
        high.y = std::max(high.y, local.y);
    }
    Box visible = bounds.clipped({low.x, low.y, high.x - low.x, high.y - low.y});
    if (visible.empty())
        return;
    constexpr int side = 64;
    const auto columns = std::max(1, int(std::round(bounds.w / 10)));
    const auto rows = std::max(1, int(std::round(bounds.h / 10)));
    const auto dx = bounds.w / columns, dy = bounds.h / rows;
    auto pattern = [](int w, int h) {
        // One texture for full tiles and three for the variable edge tiles.
        static thread_local std::array<ui::Picture, 4> cache;
        auto& result = cache[(w < side) + 2 * (h < side)];
        if (result && int(result->width) == w && int(result->height) == h)
            return result;
        auto image = std::make_shared<ui::Image>(w, h);
        auto* dest = image->rgba.data();
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const auto shade = ((x + y) & 1) ? 213 : 242;
                *dest++ = shade;
                *dest++ = shade;
                *dest++ = shade;
                *dest++ = 255;
            }
        result = std::move(image);
        return result;
    };
    auto clipped = p.clipped(viewport);
    const auto x0 = std::max(0, int((visible.x - bounds.x) / dx) / side * side);
    const auto y0 = std::max(0, int((visible.y - bounds.y) / dy) / side * side);
    for (int y = y0; y < rows && bounds.y + y * dy < visible.y + visible.h; y += side)
        for (int x = x0; x < columns && bounds.x + x * dx < visible.x + visible.w; x += side) {
            const auto w = std::min(side, columns - x), h = std::min(side, rows - y);
            Box tile{bounds.x + x * dx, bounds.y + y * dy, w * dx, h * dy};
            if (!transform.bounds(tile).clipped(viewport).empty())
                clipped.transformed_image(tile, pattern(w, h), transform, {1, 1, 1, 1}, ui::Sampling::Nearest);
        }
}
}  // namespace
bool App::subview_shortcut(std::string_view command) {
    if (!window || !view_pointer || scene().modal() || scene().popup() || home.visible || gesture || dragging)
        return false;
    const auto hit = scene().hit(*view_pointer, pointer_surface);
    if (!hit || (scene().captured() && hit != scene().captured()))
        return false;
    const auto r = scene().bounds(hit);
    const auto actual = [&](const ui::Picture& pic) {
        if (!pic)
            return 1.;
        const auto area = fit(r.inset(3), pic->width, pic->height);
        return area.w > 0 ? double(pic->width) / area.w : 1.;
    };
    for (auto& [view, v] : panels.layout.panels) {
        if (v.kind != Panel::Subview)
            continue;
        bool handled = false;
        if (v.subview_mode == Source::Sheet) {
            auto at = page_images.canvases.find(view);
            if (at == page_images.canvases.end() || at->second != hit || !xview.readers.contains(view))
                continue;
            auto& reader = xview.readers.at(view);
            auto page = page_images.cache.find(reader.page);
            handled = nav::shortcut(reader.pose, command, r, *view_pointer,
                                    page == page_images.cache.end() ? 1. : actual(page->second.image));
        } else if (panels.control(view, SubviewImage) == hit) {
            auto which = subview.value_or(0);
            if (!which && v.subview_mode == Source::Drawing) {
                auto refs = project.references();
                which =
                    refs.empty() ? adjacent(-1).value_or(adjacent(1).value_or(project.active_id())) : refs.front().id;
            }
            const auto scale = command == "VIEW_DEFAULT" ? actual(subview_source(view, which)) : 1.;
            handled = nav::shortcut(v, command, r, *view_pointer, scale);
        }
        if (handled) {
            panels.changed = true;
            scene().invalidate(hit);
            return true;
        }
    }
    return false;
}
ui::Picture App::subview_source(Id view, DrawingId which) {
    const auto panel = panels.layout.panels.find(view);
    if (panel == panels.layout.panels.end())
        return {};
    const auto& v = panel->second;
    if (v.subview_mode == Source::Video) {
        auto& tracks = project.media().tracks();
        if (v.subview_index >= tracks.size() || !video_frame || !matches_video(video_frame, video_frame->frame))
            return {};
        const auto& item = tracks[v.subview_index];
        if (!item.at(motion ? visible_motion_frame.value_or(motion_frame) : frame, project.frame_rate()))
            return {};
        auto it = video_frame->pictures.find(item.id);
        return it == video_frame->pictures.end() ? nullptr : it->second;
    }
    if (v.subview_mode == Source::Picture)
        return browser_source(view);
    auto it = cache.find(which);
    if (it == cache.end())
        return {};
    return it->second.picture ? it->second.picture : it->second.thumb;
}
void App::subview_sheet(Id view, Box b) {
    Widget w{SubviewImage, PanelScroll, Kind::Canvas, b};
    w.accepts_trackpad = true;
    w.context_menu = true;
    w.tip = tr("reference.sheet_tip");
    w.paint = [this, view](auto& p, Box r) {
        auto c = sheet_colors();
        p.box(r, c.background, 5);
        if (!project.sheet())
            return;
        auto& v = panels.layout.panels.at(view);
        auto& data = project.sheet()->data();
        auto& tracks = layers(data, bank);
        const auto total = std::size_t(data.general.frame_count);
        auto count = std::max<std::size_t>(1, std::min(tracks.size(), std::size_t(std::max(1.f, (r.w - 36) / 49))));
        auto rows = std::max<std::size_t>(1, std::min(total, std::size_t(std::max(1.f, (r.h - 24) / 22))));
        auto focus = motion ? motion_frame : frame;
        auto first = v.manual_page ? std::min(total - rows, v.page)
                                   : std::min(total - rows, focus > rows / 2 ? focus - rows / 2 : 0);
        auto start =
            v.manual_page ? std::min(tracks.size() - count, v.track_page) : std::min(tracks.size() - count, track);
        v.shown = rows;
        v.page = first;
        v.track_page = start;
        v.visible_tracks = count;
        const float width = (r.w - 36) / count;
        p.box({r.x, r.y, r.w, 23}, c.elevated, 4);
        p.text({r.x, r.y, 36, 23}, tr("xsheet.frames"), c.secondary, 10, Align::Center);
        for (std::size_t i = 0; i < count; ++i) {
            auto& t = tracks[start + i];
            p.text({r.x + 36 + width * i, r.y, width, 23}, decode_native_preference_text(t.name, project.encoding()),
                   c.ink, 12, Align::Center);
        }
        for (std::size_t j = 0; j < rows; ++j) {
            auto f = first + j;
            float y = r.y + 24 + 22 * j;
            if (f == focus)
                p.box({r.x, y, r.w, 22}, c.hover, 3);
            p.box({r.x, y, r.w, 1}, f % data.general.fps ? c.edge : c.accent);
            p.text({r.x, y, 34, 22}, std::to_string(f + 1), f == focus ? c.accent : c.secondary, 11, Align::Center);
            for (std::size_t i = 0; i < count; ++i) {
                auto& cell = tracks[start + i].cells[f];
                Box box{r.x + 36 + width * i, y, width, 22};
                p.box({box.x, y, 1, 22}, c.edge);
                if ((cell.marker & 15) != 0)
                    p.text(box, exposure_marker(cell, project.encoding()), c.ink, 12, Align::Center);
                else if (held_label(data, bank, start + i, f, project.encoding()))
                    p.box({box.x + width / 2, y + 5, 1, 12}, c.secondary);
                if (bank == ScoreBank::Derived)
                    paint_completion(p, box, start + i, f, cell.marker == 1);
                if ((cell.marker & 15) == 1 && (!project.film_versions().empty() || !project.track_roles().empty()))
                    paint_version_marks(p, box, project, project.resolve(bank, start + i, f).value_or(0));
            }
        }
    };
    w.on_event = [this, view](auto& s, Id id, const auto& e) {
        if (!s.contains(id) || !panels.layout.panels.contains(view) || !project.sheet())
            return;
        auto& v = panels.layout.panels.at(view);
        if (e.type == ui::Input::Down) {
            previous = e.position;
            return;
        }
        if (e.type == ui::Input::Action)
            return;
        const auto& info = project.sheet()->data().general;
        if (e.type == ui::Input::Context) {
            const auto box = s.bounds(id);
            const auto x = e.position.x - box.x - 36, y = e.position.y - box.y - 24;
            if (x < 0 || box.w <= 36 || !v.visible_tracks || y >= 22 * v.shown || motion || playing)
                return;
            const auto col = std::size_t(x / (box.w - 36) * v.visible_tracks);
            if (y < 0) {
                if (col < v.visible_tracks && v.track_page + col < std::size_t(info.layer_count))
                    assign_track_role(project.film_track(bank, v.track_page + col));
                return;
            }
            Placement at{bank, v.track_page + col, v.page + std::size_t(y / 22)};
            if (col >= v.visible_tracks || at.track >= std::size_t(info.layer_count) ||
                at.frame >= std::size_t(info.frame_count))
                return;
            auto owner = project.resolve(at.bank, at.track, at.frame);
            if (!owner)
                return;
            s.context_menu(id, e.position,
                           {{tr("versions.addSupervisor"), "supervisor"},
                            {tr("versions.addChief"), "chief"},
                            {tr("versions.title"), "versions"}},
                           [this, at, owner, serial = project_serial](std::string_view action) {
                               if (project_serial != serial || !project.sheet() ||
                                   project.resolve(at.bank, at.track, at.frame) != owner)
                                   return;
                               if (action == "versions")
                                   show_versions(*owner);
                               else if (action == "supervisor" || action == "chief")
                                   assign_version_at(at, action == "chief" ? FilmStage::Chief : FilmStage::Supervisor);
                           });
            return;
        }
        double dx{}, dy{};
        if (e.type == ui::Input::Wheel || e.type == ui::Input::Pan) {
            double scale = e.type == ui::Input::Wheel ? 22 : 1;
            dx = (e.type == ui::Input::Wheel ? -e.wheel.x : e.wheel.x) * scale;
            dy = e.wheel.y * scale;
        } else if (e.type == ui::Input::Move && s.captured() == id) {
            dx = e.position.x - previous.x;
            dy = e.position.y - previous.y;
            previous = e.position;
        } else
            return;
        double rows = std::max(0., double(info.frame_count) - v.shown),
               cols = std::max(0., double(info.layer_count) - v.visible_tracks);
        auto y = std::clamp(double(v.page) + v.pan.y - dy / 22, 0., rows);
        auto x = std::clamp(double(v.track_page) + v.pan.x - dx / 50, 0., cols);
        v.page = std::size_t(y);
        v.track_page = std::size_t(x);
        v.pan = {float(x - v.track_page), float(y - v.page)};
        v.manual_page = true;
        s.invalidate(id);
    };
    put(std::move(w));
}
void App::subview_panel(Box b, bool navigator) {
    const Id view = panels.building;
    auto& v = panels.layout.panels.at(view);
    if (b.h < 16 || b.w < 25)
        return;
    const auto id = navigator ? NavigatorImage : SubviewImage;
    const bool controls = !navigator && b.h >= 97 && b.w >= 122;
    const float y = controls ? 33 : 2;
    Box region{5, y, std::max(1.f, b.w - 10), std::max(1.f, b.h - y - (controls ? 34.f : 4.f))};
    if (controls) {
        constexpr const char* titles[]{"reference.drawing", "xsheet.title", "reference.image", "reference.video"};
        constexpr Glyph marks[]{Glyph::Pen, Glyph::Sheet, Glyph::Photo, Glyph::Movie};
        std::vector<SwitchChoice> sources;
        float span = (b.w - 34) / 4;
        for (unsigned i = 0; i < 4; ++i) {
            auto choose = [this, view, i] {
                auto& v = panels.layout.panels.at(view);
                if (Source(i) == Source::Picture && v.subview_mode == Source::Picture) {
                    open_browser(view, !browsers[view].grid);
                    return;
                }
                if (v.subview_mode != Source(i)) {
                    // A compositor may paint the previous scene before layout.
                    // Publish the per-panel browser before changing its mode.
                    if (Source(i) == Source::Picture)
                        browsers.try_emplace(view);
                    v.subview_mode = Source(i);
                    nav::fit_view(v);
                    v.manual_page = false;
                    panels.changed = rebuild = true;
                }
            };
            sources.push_back({20800 + i, tr(titles[i]), choose, span < 54 ? std::optional(marks[i]) : std::nullopt});
        }
        switch_row(20800, PanelScroll, {3, 0, 4 * span - 2, 30}, std::move(sources), std::size_t(v.subview_mode));
        icon(20804, PanelScroll, {b.w - 30, 1, 27, 27}, Glyph::More, tr("reference.manage"), [this, view] {
            auto id = panels.control(view, 20804).value();
            auto area = scene().bounds(id);
            gallery_menu(view, id, {area.x, area.y + area.h});
        });
    }
    if (!navigator && v.subview_mode == Source::Sheet && !project.sheet_images().empty() && controls) {
        const auto create = [this] { cut_page(CutPage::Timeline); };
        const bool ready = project.can_add_timeline() && !motion && !writing() && !cut.job.valid();
        if (!project.sheet()) {
            button(TimelineCreate, PanelScroll, {5, y, b.w - 10, 25},
                   "+ " + tr((project.clip_file() ? "timing.addClip" : "timing.newPage")), create, false, ready);
            sheet_image_view(view, PanelScroll, {5, region.y + 29, b.w - 10, b.h - region.y - 32});
            return;
        }
        auto& reader = xview.readers[view];
        const auto w = (b.w - 41) * .5f;
        icon(TimelineCreate, PanelScroll, {b.w - 30, y, 25, 25}, Glyph::Add,
             tr((project.clip_file() ? "timing.addClip" : "timing.newPage")), create, false, ready, 15);
        auto choose_page = [this, view](bool page) {
            xview.readers[view].original = page;
            rebuild = true;
        };
        button(
            SubviewGrid, PanelScroll, {5, y, w, 25}, tr("sheet_pages.grid"), [choose_page] { choose_page(false); },
            !reader.original);
        button(
            SubviewOriginal, PanelScroll, {8 + w, y, w, 25}, tr("sheet_pages.original"),
            [choose_page] { choose_page(true); }, reader.original);
        region.y += 29;
        region.h = std::max(1.f, region.h - 29);
        if (reader.original) {
            sheet_image_view(view, PanelScroll, {5, region.y, b.w - 10, b.h - region.y - 3});
            return;
        }
    }
    DrawingId which{};
    if (navigator)
        which = project.blank() ? 0 : project.active_id();
    else if (v.subview_mode == Source::Drawing) {
        if (subview)
            which = *subview;
        else if (!project.references().empty())
            which = project.references().front().id;
        else if (auto prior = adjacent(-1))
            which = *prior;
        else if (auto next = adjacent(1))
            which = *next;
        else
            which = project.active_id();
    }
    auto& movies = project.media().tracks();
    std::string name, notice;
    std::vector<std::string> names;
    std::vector<std::size_t> indices;
    std::size_t selected{};
    if (!navigator && v.subview_mode == Source::Picture) {
        if (picture_browser(view, b, controls, notice))
            return;
        if (controls && region.h >= 60)
            layer_bar(view, region);
    } else if (v.subview_mode == Source::Video) {
        for (std::size_t i = 0; i < movies.size(); ++i)
            if (movies[i].info.video()) {
                if (i == v.subview_index)
                    selected = names.size();
                names.push_back("V" + std::to_string(names.size() + 1) + " · " + movies[i].name);
                indices.push_back(i);
            }
        if (!names.empty()) {
            v.subview_index = indices.at(selected);
            name = names.at(selected);
            notice = tr("reference.no_frame");
        } else
            notice = tr("media.empty");
    } else if (which)
        name = project.drawing(which).name;
    if (!navigator && v.subview_mode == Source::Sheet)
        subview_sheet(view, region);
    else {
        Widget picture{id, PanelScroll, Kind::Canvas, region};
        picture.context_menu = !navigator;
        picture.accepts_trackpad = !navigator;
        picture.tip = tr(navigator      ? "palettes.click_to_center_the_canvas_here"
                         : v.pick_color ? "reference.pick"
                                        : "palettes.drag_to_pan_scroll_to_zoom_this_view");
        picture.paint = [this, view, which, navigator, notice, mode = v.subview_mode](ui::Painter& p, Box r) {
            auto c = ui::palette(scene().theme());
            p.box(r, c.background, 6);
            auto panel = panels.layout.panels.find(view);
            if (panel == panels.layout.panels.end() || panel->second.subview_mode != mode)
                return;
            const auto& v = panel->second;
            auto pic = subview_source(view, which);
            if (!pic) {
                p.text(r,
                       notice.empty() ? tr(v.subview_mode == Source::Picture ? "reference.loading"
                                                                             : "palettes.waiting_for_drawing")
                                      : notice,
                       c.secondary, 12, Align::Center);
                return;
            }
            auto area = image_area(r, v, pic);
            if (area.empty())
                return;
            const auto transform = nav::transform(v, area);
            if (!navigator && v.subview_mode == Source::Picture)
                transparency_grid(p, area, transform, r);
            p.transformed_image(area, pic, transform, {1, 1, 1, 1},
                                area.w / pic->width >= 1 ? ui::Sampling::Nearest : ui::Sampling::Linear,
                                !navigator && v.subview_mode == Source::Picture ? gallery_source : 0);
            if (v.subview_mode == Source::Picture && !notice.empty()) {
                Box label{r.x + 4, r.y + 4, std::min(147.f, r.w - 8), 20};
                p.box(label, c.elevated, 5);
                p.text(label, notice, c.ink, 10, Align::Center);
            }
            if (navigator && !paper.empty() && scene().contains(Canvas)) {
                auto box = scene().bounds(Canvas);
                std::array<ui::Point, 4> points{
                    {{box.x, box.y}, {box.x + box.w, box.y}, {box.x + box.w, box.y + box.h}, {box.x, box.y + box.h}}};
                auto clipped = p.clipped(area);
                for (auto& q : points) {
                    auto raw = paper_transform.unmap(q);
                    q = {area.x + area.w * (raw.x - paper.x) / paper.w, area.y + area.h * (raw.y - paper.y) / paper.h};
                }
                for (int i = 0; i < 4; ++i)
                    clipped.line(points[i], points[(i + 1) % 4], ui::Color::rgb(0xdb635b), 1.5f);
            }
        };
        picture.on_event = [this, view, which, navigator, contact = std::make_shared<ViewDrag>()](auto& s, Id id,
                                                                                                  const ui::Event& e) {
            auto& drag = *contact;
            if (!s.contains(id) || !panels.layout.panels.contains(view))
                return;
            auto& v = panels.layout.panels.at(view);
            auto r = s.bounds(id);
            using enum ui::Input;
            if (e.type == Context) {
                subview_tap.reset();
                gallery_menu(view, id, e.position, which);
                return;
            }
            if (e.type == Wheel || e.type == Magnify) {
                double factor = e.type == Magnify ? e.wheel.y : std::exp(e.wheel.y * .1);
                if (navigator)
                    zoom_at({paper.x + paper.w / 2 - pan.x, paper.y + paper.h / 2 - pan.y}, factor);
                else if (e.type == Wheel || preferences_.trackpad_zoom) {
                    nav::adjust(v, r, e.position, e.position, factor, 0);
                    s.invalidate(id);
                    panels.changed = true;
                }
                return;
            }
            if (e.type == Rotate && !navigator && preferences_.trackpad_rotate) {
                nav::adjust(v, r, e.position, e.position, 1, e.rotation);
                s.invalidate(id);
                panels.changed = true;
                return;
            }
            if (e.type == SmartMagnify && !navigator && preferences_.trackpad_zoom) {
                nav::fit_view(v);
                s.invalidate(id);
                panels.changed = true;
                return;
            }
            if (e.type == Pan && !navigator && preferences_.trackpad_pan) {
                v.pan.x += e.wheel.x;
                v.pan.y += e.wheel.y;
                panels.changed = true;
                s.invalidate(id);
                return;
            }
            if (e.type == Cancel) {
                close_deck();
                drag = {};
                return;
            }
            if (e.type != Down && e.type != Up && !(e.type == Move && s.captured() == id))
                return;
            if (!navigator && e.type == Down) {
                auto mask = contact_modifiers(e.modifiers);
                auto rule = modifier_rule(mask);
                const auto action = rule ? rule->action : Native;
                auto tool = rule ? native_tool(action).value_or(keys.target(options.tool)) : keys.target(options.tool);
                if (action == DragRotate)
                    tool = Tool::Rotate;
                if (action == DragZoom)
                    tool = Tool::Zoom;
                if (e.button == 2 || (space_modifier() && action != DragRotate && action != DragZoom))
                    tool = Tool::Hand;
                drag = {tool,
                        e.position,
                        {v.zoom, v.pan, v.rotation, v.mirror_x, v.mirror_y},
                        true,
                        bool(mask & keys.zoom_out_mask) && action != DragZoom,
                        false,
                        e.clicks == 2};
                if (tool == Tool::Rotate && e.clicks >= 2) {
                    nav::adjust(v, r, nav::mid(r), nav::mid(r), 1, -v.rotation);
                    drag.down = false;
                    s.invalidate(id);
                    panels.changed = true;
                    return;
                }
            }
            if (!navigator && !drag.down)
                return;
            if (!navigator && (e.type == Move || e.type == Up))
                drag.moved |=
                    std::hypot(e.position.x - drag.start.x, e.position.y - drag.start.y) > ui::drag_threshold(e.device);
            if (!navigator && v.subview_mode == Source::Picture && drag.moved && drag.tool != Tool::Hand &&
                drag.tool != Tool::Rotate && drag.tool != Tool::Zoom && (e.type == Move || e.type == Up) &&
                !r.contains(e.position)) {
                auto item = browser_images.detail.find(view);
                if (item != browser_images.detail.end()) {
                    auto& browser = browsers[view];
                    auto shown = browser.layer > 0 || browser.scrub ? browser_source(view) : ui::Picture{};
                    if (drag_reference(e, e.type == Up, shown ? 0 : item->second.drawing, &item->second, shown, {},
                                       browser.directory_lease)) {
                        v.pan = drag.pose.pan;
                        if (e.type == Up)
                            drag.down = false;
                        s.invalidate(id);
                        return;
                    }
                }
            } else if (!navigator && e.type == Move)
                close_deck();
            if (e.type == Up) {
                drag.down = false;
                if (!navigator && !drag.moved && !v.pick_color && !space_modifier() && drag.tool != Tool::Rotate &&
                    drag.tool != Tool::Zoom)
                    if (auto item = subview_item(view, which); item && double_open(view, *item, e, drag.twice))
                        return;
            }
            if (!navigator && (drag.tool == Tool::Zoom || drag.tool == Tool::Rotate)) {
                auto pose = drag.pose;
                const auto dx = e.position.x - drag.start.x, dy = e.position.y - drag.start.y;
                if (!drag.moved && (e.type != Up || drag.tool != Tool::Zoom))
                    return;
                if (drag.tool == Tool::Zoom) {
                    const auto factor =
                        e.type == Up && !drag.moved ? (drag.out ? .8 : 1.25) : std::exp((dx - dy) * .009);
                    nav::adjust(pose, r, drag.start, drag.start, factor, 0);
                } else {
                    auto c = nav::mid(r);
                    const double diff = std::atan2(e.position.y - c.y, e.position.x - c.x) -
                                        std::atan2(drag.start.y - c.y, drag.start.x - c.x);
                    nav::adjust(pose, r, c, c, 1, diff * 180. / std::numbers::pi);
                }
                v.pan = pose.pan;
                v.zoom = pose.zoom;
                v.rotation = pose.rotation;
                s.invalidate(id);
                panels.changed = true;
                return;
            }
            if (navigator) {
                if (paper.empty() || e.type == Up)
                    return;
                auto scale = std::min((r.w - 6) / paper.w, (r.h - 6) / paper.h);
                if (scale <= 0)
                    return;
                auto x = (e.position.x - r.x - r.w / 2) / scale, y = (e.position.y - r.y - r.h / 2) / scale;
                const ui::Point anchor{paper.x + paper.w / 2, paper.y + paper.h / 2};
                const auto selected = paper_transform.map({anchor.x + x, anchor.y + y});
                pan = {anchor.x - selected.x, anchor.y - selected.y};
                s.invalidate(Canvas);
                redraw(NavigatorImage);
            } else if (v.pick_color && drag.tool != Tool::Hand && !space_modifier() && e.button != 2) {
                auto pic = subview_source(view, which);
                if (!pic)
                    return;
                auto box = image_area(r, v, pic);
                const auto sample_at = nav::transform(v, box).unmap(e.position);
                if (!box.contains(sample_at))
                    return;
                auto x = std::min(pic->width - 1, unsigned((sample_at.x - box.x) * pic->width / box.w));
                auto y = std::min(pic->height - 1, unsigned((sample_at.y - box.y) * pic->height / box.h));
                auto* sample = pic->rgba.data() + 4 * (std::size_t(y) * pic->width + x);
                if (!sample[3]) {
                    if (e.type == Up) {
                        transparent_ink = true;
                        sync_colors();
                    }
                    return;
                }
                auto color = unsigned(sample[0] << 16 | sample[1] << 8 | sample[2]);
                set_color(color, e.type == Up);
                auto& pins = preferences_.liquid.favorites;
                if (e.type == Up && v.register_color && std::ranges::find(pins, color) == pins.end())
                    toggle_favorite();
            } else if (e.type == Move) {
                auto dx = e.position.x - previous.x, dy = e.position.y - previous.y;
                v.pan.x += dx;
                v.pan.y += dy;
                if (v.sync_view && !paper.empty() && s.contains(Canvas)) {
                    auto pic = subview_source(view, which);
                    if (pic) {
                        auto area = image_area(r, v, pic);
                        if (!area.empty()) {
                            pan.x += dx * paper.w / area.w;
                            pan.y += dy * paper.h / area.h;
                            s.invalidate(Canvas);
                            redraw(NavigatorImage);
                        }
                    }
                }
                s.invalidate(id);
                panels.changed = true;
            }
            previous = e.position;
        };
        put(std::move(picture));
    }
    if (!controls || v.subview_mode == Source::Picture)
        return;
    float bottom = b.h - 31;
    if (v.subview_mode == Source::Sheet) {
        button(
            841, PanelScroll, {5, bottom, b.w - 10, 27}, tr("reference.follow"),
            [this, view] {
                auto& panel = panels.layout.panels.at(view);
                panel.manual_page = false;
                panel.pan = {};
                rebuild = true;
            },
            !v.manual_page);
        return;
    }
    auto choose = [this, view, indices](std::size_t index) {
        auto& v = panels.layout.panels.at(view);
        if (v.subview_mode == Source::Video)
            v.subview_index = indices.at(index);
        v.pan = {};
        v.zoom = 1;
        rebuild = panels.changed = true;
    };
    auto step = [this, which, view, selected, size = names.size(), choose](int d) {
        if (panels.layout.panels.at(view).subview_mode == Source::Drawing) {
            if (which)
                if (auto next = project.neighbor(which, d, true)) {
                    subview = next;
                    request(*next, true);
                    rebuild = true;
                }
        } else if (size)
            choose((selected + size + d) % size);
    };
    bool nav = b.w >= 221;
    if (nav) {
        icon(
            840, PanelScroll, {3, bottom, 24, 28}, Glyph::Back, tr("palettes.previous_reference"), [step] { step(-1); },
            false, true, 15);
        icon(
            841, PanelScroll, {28, bottom, 24, 28}, Glyph::Forward, tr("palettes.next_reference"), [step] { step(1); },
            false, true, 15);
    }
    const float left = nav ? 54.f : 3.f;
    auto title = Box{left, bottom, std::max(1.f, b.w - left - 101), 28};
    if (v.subview_mode == Source::Video) {
        if (names.empty())
            button(842, PanelScroll, title, tr("reference.open"), [this, view] { open_media(); });
        else
            dropdown(842, PanelScroll, title, names, selected, choose);
        icon(
            843, PanelScroll, {b.w - 99, bottom, 27, 28}, Glyph::Folder, tr("reference.open"),
            [this, view] { open_media(); }, false, true, 16);
    } else {
        label(842, PanelScroll, title, name, 11, Align::Center);
        icon(
            843, PanelScroll, {b.w - 99, bottom, 27, 28}, Glyph::Pin, tr("palettes.pin_or_follow_reference"),
            [this, which] {
                if (subview)
                    subview.reset();
                else if (which)
                    subview = which;
                rebuild = true;
            },
            bool(subview), true, 16);
    }
    glass_toggle(
        845, PanelScroll, {b.w - 71, bottom, 40, 28}, tr("reference.pick"), v.pick_color,
        [this, view] {
            auto& panel = panels.layout.panels.at(view);
            panel.pick_color = !panel.pick_color;
            rebuild = panels.changed = true;
        },
        true, tr("reference.pick"), view, Glyph::Dropper);
    icon(
        844, PanelScroll, {b.w - 30, bottom, 27, 28}, Glyph::Fit, tr("palettes.fit_sub_view"),
        [this, view] {
            auto& v = panels.layout.panels.at(view);
            nav::fit_view(v);
            rebuild = panels.changed = true;
        },
        false, true, 16);
}
}  // namespace retas::studio
