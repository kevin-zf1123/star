#include "app.hpp"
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
Box image_area(Box r, const PanelView& v, const ui::Picture& pic) {
    auto b = fit(r.inset(3), pic->width, pic->height);
    b.x += v.pan.x + float((1. - v.zoom) * b.w * .5);
    b.y += v.pan.y + float((1. - v.zoom) * b.h * .5);
    b.w *= v.zoom;
    b.h *= v.zoom;
    return b;
}
} // namespace
ui::Picture App::subview_source(Id view, DrawingId which) {
    auto& v = panels.layout.panels.at(view);
    if (v.subview_mode == Source::Video) {
        auto& tracks = project.media().tracks();
        if (v.subview_index >= tracks.size() || !media_ready() || !video_frame ||
            video_frame->serial != project_serial)
            return {};
        auto it = video_frame->pictures.find(tracks[v.subview_index].id);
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
    w.tip = tr("reference.sheet_tip");
    w.paint = [this, view](auto& p, Box r) {
        auto c = ui::palette(scene().theme());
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
            p.text({r.x + 36 + width * i, r.y, width, 23},
                   decode_native_preference_text(t.name, project.encoding()),
                   c.ink,
                   12,
                   Align::Center);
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
        double dx{}, dy{};
        if (e.type == ui::Input::Wheel || e.type == ui::Input::Pan) {
            double scale = e.type == ui::Input::Wheel ? 22 : 1;
            dx = e.wheel.x * scale;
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
        constexpr Glyph marks[]{Glyph::Pen, Glyph::Sheet, Glyph::File, Glyph::Movie};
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
                    v.subview_mode = Source(i);
                    v.pan = {};
                    v.zoom = 1;
                    v.manual_page = false;
                    panels.changed = rebuild = true;
                }
            };
            sources.push_back({20800+i,tr(titles[i]),choose,span<54?std::optional(marks[i]):std::nullopt});
        }
        switch_row(20800,PanelScroll,{3,0,4*span-2,30},std::move(sources),std::size_t(v.subview_mode));
        icon(20804, PanelScroll, {b.w - 30, 1, 27, 27}, Glyph::More, tr("reference.manage"), [this, view] {
            auto id = panels.control(view, 20804).value();
            auto area = scene().bounds(id);
            gallery_menu(view, id, {area.x, area.y + area.h});
        });
    }
    if (!navigator && v.subview_mode == Source::Sheet && !project.sheet_images().empty() && controls) {
        if(!project.sheet()) {
            sheet_image_view(view,PanelScroll,{5,region.y,b.w-10,b.h-region.y-3});
            return;
        }
        auto& reader = xview.readers[view];
        const auto w = (b.w - 13) * .5f;
        auto choose_page = [this, view](bool page) {
            xview.readers[view].original = page;
            rebuild = true;
        };
        button(
            SubviewGrid,
            PanelScroll,
            {5, y, w, 25},
            tr("sheet_pages.grid"),
            [choose_page] { choose_page(false); },
            !reader.original);
        button(
            SubviewOriginal,
            PanelScroll,
            {8 + w, y, w, 25},
            tr("sheet_pages.original"),
            [choose_page] { choose_page(true); },
            reader.original);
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
        if(controls && region.h>=60 && layer_bar(view,{5,region.y,region.w,29})) {
            region.y+=33;
            region.h-=33;
        }
    } else if (v.subview_mode == Source::Video) {
        for (std::size_t i = 0; i < movies.size(); ++i)
            if (movies[i].info.video()) {
                if (i == v.subview_index)
                    selected = names.size();
                names.push_back(movies[i].name);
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
        picture.paint = [this, view, which, navigator, notice](ui::Painter& p, Box r) {
            auto c = ui::palette(scene().theme());
            p.box(r, c.background, 6);
            const auto& v = panels.layout.panels.at(view);
            auto pic = subview_source(view, which);
            if (!pic) {
                p.text(r,
                       notice.empty() ? tr(v.subview_mode == Source::Picture ? "reference.loading"
                                                                             : "palettes.waiting_for_drawing")
                                      : notice,
                       c.secondary,
                       12,
                       Align::Center);
                return;
            }
            auto area = image_area(r, v, pic);
            if (area.empty())
                return;
            p.image(area, pic, 1, area.w / pic->width >= 1 ? ui::Sampling::Nearest : ui::Sampling::Linear);
            if (v.subview_mode == Source::Picture && !notice.empty()) {
                Box label{r.x + 4, r.y + 4, std::min(147.f, r.w - 8), 20};
                p.box(label, c.elevated, 5);
                p.text(label, notice, c.ink, 10, Align::Center);
            }
            if (navigator && !paper.empty() && scene().contains(Canvas)) {
                auto box = scene().bounds(Canvas);
                std::array<ui::Point, 4> points{{{box.x, box.y},
                                                 {box.x + box.w, box.y},
                                                 {box.x + box.w, box.y + box.h},
                                                 {box.x, box.y + box.h}}};
                auto clipped = p.clipped(area);
                for (auto& q : points) {
                    auto raw = paper_transform.unmap(q);
                    q = {area.x + area.w * (raw.x - paper.x) / paper.w,
                         area.y + area.h * (raw.y - paper.y) / paper.h};
                }
                for (int i = 0; i < 4; ++i)
                    clipped.line(points[i], points[(i + 1) % 4], ui::Color::rgb(0xdb635b), 1.5f);
            }
        };
        picture.on_event = [this, view, which, navigator](auto& s, Id id, const ui::Event& e) {
            if (!s.contains(id) || !panels.layout.panels.contains(view)) return;
            auto& v = panels.layout.panels.at(view);
            auto r = s.bounds(id);
            using enum ui::Input;
            if (e.type == Context) {
                gallery_menu(view, id, e.position);
                return;
            }
            if (e.type == Wheel || e.type == Magnify) {
                double factor = e.type == Magnify ? e.wheel.y : std::exp(e.wheel.y * .1);
                if (navigator)
                    zoom_at({paper.x + paper.w / 2 - pan.x, paper.y + paper.h / 2 - pan.y}, factor);
                else if (std::isfinite(factor) && factor > 0) {
                    auto next = std::clamp(v.zoom * factor, .1, 64.);
                    v.pan.x -= float((e.position.x - r.x - r.w * .5f - v.pan.x) * (next / v.zoom - 1));
                    v.pan.y -= float((e.position.y - r.y - r.h * .5f - v.pan.y) * (next / v.zoom - 1));
                    v.zoom = next;
                    s.invalidate(id);
                    panels.changed = true;
                }
                return;
            }
            if (e.type == Pan && !navigator) {
                v.pan.x += e.wheel.x;
                v.pan.y += e.wheel.y;
                panels.changed = true;
                s.invalidate(id);
                return;
            }
            if (e.type != Down && e.type != Up && !(e.type == Move && s.captured() == id))
                return;
            if (navigator) {
                if (paper.empty() || e.type == Up)
                    return;
                auto scale = std::min((r.w - 6) / paper.w, (r.h - 6) / paper.h);
                if (scale <= 0)
                    return;
                auto x = (e.position.x - r.x - r.w / 2) / scale, y = (e.position.y - r.y - r.h / 2) / scale;
                pan = {-paper_transform.x.x * x - paper_transform.y.x * y,
                       -paper_transform.x.y * x - paper_transform.y.y * y};
                s.invalidate(Canvas);
                redraw(NavigatorImage);
            } else if (v.pick_color && !space_modifier() && e.button != 2) {
                auto pic = subview_source(view, which);
                if (!pic)
                    return;
                auto box = image_area(r, v, pic);
                if (!box.contains(e.position))
                    return;
                auto x = std::min(pic->width - 1, unsigned((e.position.x - box.x) * pic->width / box.w));
                auto y = std::min(pic->height - 1, unsigned((e.position.y - box.y) * pic->height / box.h));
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
            841,
            PanelScroll,
            {5, bottom, b.w - 10, 27},
            tr("reference.follow"),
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
            840,
            PanelScroll,
            {3, bottom, 24, 28},
            Glyph::Back,
            tr("palettes.previous_reference"),
            [step] { step(-1); },
            false,
            true,
            15);
        icon(
            841,
            PanelScroll,
            {28, bottom, 24, 28},
            Glyph::Forward,
            tr("palettes.next_reference"),
            [step] { step(1); },
            false,
            true,
            15);
    }
    const float left = nav ? 54.f : 3.f;
    auto title = Box{left, bottom, std::max(1.f, b.w - left - 101), 28};
    if (v.subview_mode == Source::Video) {
        if (names.empty())
            button(842, PanelScroll, title, tr("reference.open"), [this, view] { open_media(); });
        else
            dropdown(842, PanelScroll, title, names, selected, choose);
        icon(
            843,
            PanelScroll,
            {b.w - 99, bottom, 27, 28},
            Glyph::Folder,
            tr("reference.open"),
            [this, view] { open_media(); },
            false,
            true,
            16);
    } else {
        label(842, PanelScroll, title, name, 11, Align::Center);
        icon(
            843,
            PanelScroll,
            {b.w - 99, bottom, 27, 28},
            Glyph::Pin,
            tr("palettes.pin_or_follow_reference"),
            [this, which] {
                if (subview)
                    subview.reset();
                else if (which)
                    subview = which;
                rebuild = true;
            },
            bool(subview),
            true,
            16);
    }
    glass_toggle(845,PanelScroll,{b.w-71,bottom,40,28},tr("reference.pick"),v.pick_color,[this,view] {
        auto& panel=panels.layout.panels.at(view);
        panel.pick_color=!panel.pick_color;
        rebuild=panels.changed=true;
    },true,tr("reference.pick"),view,Glyph::Dropper);
    icon(
        844,
        PanelScroll,
        {b.w - 30, bottom, 27, 28},
        Glyph::Fit,
        tr("palettes.fit_sub_view"),
        [this, view] {
            auto& v = panels.layout.panels.at(view);
            v.zoom = 1;
            v.pan = {};
            rebuild = panels.changed = true;
        },
        false,
        true,
        16);
}
} // namespace retas::studio
