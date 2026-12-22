#include "app.hpp"
#include "subview_navigation.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Point;
using ui::Rect;

Point center(Rect r) {
    return {r.x + r.w * .5f, r.y + r.h * .5f};
}

Rect page_rect(Rect viewport, const ui::Picture& image, const PagePose& pose) {
    auto r = fit(viewport.inset(3), image->width, image->height);
    const auto c = center(r);
    r.w *= pose.zoom;
    r.h *= pose.zoom;
    r.x = c.x - r.w * .5f + pose.pan.x;
    r.y = c.y - r.h * .5f + pose.pan.y;
    return r;
}

void constrain(PagePose& pose, Rect viewport, const ui::Picture& image) {
    if (!image || viewport.empty())
        return;
    auto r = page_rect(viewport, image, pose);
    r = subview_navigation::transform(pose, r).bounds(r);
    const auto dx = std::max(0.f, (r.w - viewport.w + 6) * .5f), dy = std::max(0.f, (r.h - viewport.h + 6) * .5f);
    pose.pan = {std::clamp(pose.pan.x, -dx, dx), std::clamp(pose.pan.y, -dy, dy)};
}

void zoom_page(PagePose& pose, Rect viewport, const ui::Picture& image, double factor, Point start, Point end) {
    if (!std::isfinite(factor) || factor <= 0)
        return;
    // Scans stay inside the viewport at fit. Pictures allow the same
    // zoom range and free pan as the subview's trackpad controls.
    const auto next = std::clamp(pose.zoom * factor, image ? 1. : .1, 64.);
    const auto c = center(viewport);
    const auto ratio = next / pose.zoom;
    pose.pan = {float(end.x - c.x - (start.x - c.x - pose.pan.x) * ratio),
                float(end.y - c.y - (start.y - c.y - pose.pan.y) * ratio)};
    pose.zoom = next;
    constrain(pose, viewport, image);
}
}  // namespace

void App::sheet_display(SheetDisplay mode) {
    if (!project.sheet() && xview.open && mode == SheetDisplay::Grid) {
        toggle_sheet();
        return;
    }
    if (!project.sheet() || (mode != SheetDisplay::Grid && project.sheet_images().empty()))
        return;
    xview.display = mode;
    xview.drag.reset();
    xview.previous_tap.reset();
    xview.focus_entry = false;
    page_images.pinch.reset();
    rebuild = true;
}

void App::change_sheet_image(Id view, std::size_t page) {
    if (page >= project.sheet_images().size())
        return;
    auto& reader = xview.readers[view];
    if (reader.page == page)
        return;
    reader.page = page;
    reader.pose = {};
    page_images.pinch.reset();
    rebuild = true;
}

void App::poll_sheet_images() {
    auto& service = page_images;
    if (service.serial != project_serial) {
        service.serial = project_serial;
        service.cache.clear();
        service.pinch.reset();
    }
    auto pages = project.sheet_images();
    std::set<std::size_t> visible;
    for (auto [view, canvas] : service.canvases) {
        auto reader = xview.readers.find(view);
        if (scene().contains(canvas) && reader != xview.readers.end() && reader->second.page < pages.size())
            visible.insert(reader->second.page);
    }
    std::erase_if(service.cache, [&](const auto& entry) { return !visible.contains(entry.first); });
    if (service.loading.valid()) {
        if (service.loading.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        PageImages::Entry result;
        try {
            result.image = service.loading.get().picture;
        } catch (const std::exception& e) {
            result.error = tr(e.what());
        }
        if (service.loading_serial == project_serial && visible.contains(service.loading_page)) {
            service.cache[service.loading_page] = std::move(result);
            for (auto [view, canvas] : service.canvases)
                if (scene().contains(canvas) && xview.readers.at(view).page == service.loading_page)
                    scene().invalidate(canvas);
        }
    }
    for (auto i : visible) {
        if (service.cache.contains(i))
            continue;
        service.loading_serial = project_serial;
        service.loading_page = i;
        try {
            service.loading = std::async(std::launch::async, [file = pages[i].file] {
                if (!fs::is_regular_file(fs::symlink_status(file)))
                    throw std::runtime_error("reference.missing");
                return media::decode_image(file);
            });
        } catch (const std::exception& e) {
            service.cache[i].error = tr(e.what());
            scene().invalidate();
        }
        break;
    }
}

void App::sheet_image_view(Id view, Id parent, Rect area) {
    const auto pages = project.sheet_images();
    if (pages.empty() || area.w < 80 || area.h < 33)
        return;
    auto& reader = xview.readers[view];
    if (reader.page >= pages.size())
        reader = {};
    const Id base = view ? SubviewSheetBox : SheetImageBox;
    const float canvas_width = area.w;
    if (area.w >= 128) {
        area.w -= 31;
        icon(
            base + 7, parent, {area.x + area.w + 3, area.y, 28, 28}, Glyph::Close, tr("sheet_pages.hide"),
            [this, view] {
                if (view) {
                    xview.readers[view].original = false;
                    if (!project.sheet() && panels.layout.panels.contains(view))
                        panels.layout.panels.at(view).subview_mode = SubviewMode::Drawing;
                    rebuild = true;
                } else {
                    sheet_display(SheetDisplay::Grid);
                }
            },
            false, true, 16);
    }
    const bool second = area.w < 235 && area.h > 125;
    const bool zoom_controls = second || area.w >= 235;
    const float h = 28.f;
    float width = area.w - (zoom_controls && !second ? 91.f : 0.f);
    const auto index = reader.page;
    std::vector<std::string> names;
    for (const auto& page : pages) {
        auto name = utf8(page.file.filename());
        if (page.slip)
            name = tr("sheet_pages.slip") + " · " + name;
        names.push_back(std::to_string(names.size() + 1) + " / " + std::to_string(pages.size()) + "   " + name);
    }
    icon(
        base + 1, parent, {area.x, area.y, h, h}, Glyph::Back, tr("sheet_pages.previous"),
        [this, view, index] {
            if (index)
                change_sheet_image(view, index - 1);
        },
        false, index != 0, 15);
    dropdown(base + 2, parent, {area.x + h + 2, area.y, width - h * 2 - 4, h}, std::move(names), index,
             [this, view](std::size_t i) { change_sheet_image(view, i); });
    icon(
        base + 3, parent, {area.x + width - h, area.y, h, h}, Glyph::Forward, tr("sheet_pages.next"),
        [this, view, index] { change_sheet_image(view, index + 1); }, false, index + 1 < pages.size(), 15);
    auto zoom = [this, view](double factor) {
        auto found = page_images.canvases.find(view);
        if (found == page_images.canvases.end() || !scene().contains(found->second))
            return;
        const auto r = scene().bounds(found->second);
        auto& state = xview.readers.at(view);
        auto image = page_images.cache.find(state.page);
        if (!factor)
            state.pose = {};
        else if (image != page_images.cache.end())
            zoom_page(state.pose, r, image->second.image, factor, center(r), center(r));
        scene().invalidate(found->second);
    };
    if (zoom_controls) {
        const auto x = second ? area.x + (area.w - 88) / 2 : area.x + width + 3, y = area.y + (second ? 31 : 0);
        button(base + 4, parent, {x, y, h, h}, "−", [zoom] { zoom(.8); }, false, true, tr("sheet_pages.zoom_out"));
        button(
            base + 5, parent, {x + 30, y, h, h}, "+", [zoom] { zoom(1.25); }, false, true, tr("sheet_pages.zoom_in"));
        icon(
            base + 6, parent, {x + 60, y, h, h}, Glyph::Fit, tr("sheet_pages.fit"), [zoom] { zoom(0); }, false, true,
            16);
    }
    const auto top = second ? 62.f : 31.f;
    area.w = canvas_width;
    ui::Widget box{base, parent, ui::Kind::Canvas, {area.x, area.y + top, area.w, area.h - top}};
    box.accepts_trackpad = true;
    box.accessible_name = utf8(pages[index].file.filename());
    box.tip = tr("sheet_pages.tip");
    box.paint = [this, view](ui::Painter& pen, Rect bounds) {
        auto c = ui::palette(scene().theme());
        pen.box(bounds, c.background, 6);
        auto& r = xview.readers.at(view);
        auto item = page_images.cache.find(r.page);
        if (item == page_images.cache.end() || !item->second.image) {
            const auto label = item == page_images.cache.end() ? tr("reference.loading") : item->second.error;
            pen.text(bounds, label, c.secondary, 12, ui::Align::Center);
            return;
        }
        auto& image = item->second.image;
        constrain(r.pose, bounds, image);
        const auto paper = page_rect(bounds, image, r.pose);
        pen.transformed_image(paper, image, subview_navigation::transform(r.pose, paper), {1, 1, 1, 1},
                              ui::Sampling::Linear);
    };
    box.on_event = [this, view](ui::Scene& s, Id id, const ui::Event& e) {
        using enum ui::Input;
        if (!s.contains(id) || !xview.readers.contains(view))
            return;
        auto& r = xview.readers.at(view);
        auto item = page_images.cache.find(r.page);
        if (item == page_images.cache.end() || !item->second.image)
            return;
        auto& image = item->second.image;
        const auto bounds = s.bounds(id);
        if (e.type == Down) {
            r.previous = e.position;
            if (e.clicks >= 2)
                r.pose = {};
        } else if (e.type == Move && s.captured() == id) {
            r.pose.pan.x += e.position.x - r.previous.x;
            r.pose.pan.y += e.position.y - r.previous.y;
            r.previous = e.position;
        } else if (e.type == Pan) {
            r.pose.pan.x += e.wheel.x;
            r.pose.pan.y += e.wheel.y;
        } else if (e.type == Wheel || e.type == Magnify) {
            zoom_page(r.pose, bounds, image, e.type == Magnify ? e.wheel.y : std::exp(e.wheel.y * .1), e.position,
                      e.position);
        } else if (e.type == Rotate && view && preferences_.trackpad_rotate)
            subview_navigation::adjust(r.pose, bounds, e.position, e.position, 1, e.rotation, 1);
        else if (e.type == SmartMagnify)
            r.pose = {};
        else
            return;
        constrain(r.pose, bounds, image);
        s.invalidate(id);
    };
    put(std::move(box));
    page_images.canvases[view] = view ? panels.control(view, base).value() : base;
}

bool App::touch_reference_image(const ui::TouchGesture& event) {
    using enum ui::Input;
    auto& pinch = page_images.pinch;
    if (event.phase == Down) {
        pinch.reset();
        if (event.start.size() != 2 || scene().modal() || scene().popup() || dialog)
            return false;
        const auto hit = scene().hit(event.start[0], event.surface);
        if (!hit || scene().hit(event.start[1], event.surface) != hit)
            return false;
        for (auto [view, id] : page_images.canvases)
            if (id == hit)
                pinch = PageImages::Pinch{view, xview.readers.at(view).pose};
        if (!pinch)
            for (const auto& [view, panel] : panels.layout.panels)
                if (panel.kind == Panel::Subview && panel.subview_mode != SubviewMode::Sheet &&
                    panels.control(view, SubviewImage) == hit) {
                    pinch = PageImages::Pinch{
                        view, {panel.zoom, panel.pan, panel.rotation, panel.mirror_x, panel.mirror_y}, true};
                    break;
                }
        if (!pinch)
            return false;
        liquid.suppress_touch_tap = true;
        liquid.navigation.reset();
        return true;
    }
    if (!pinch)
        return false;
    const auto view = pinch->view;
    std::optional<Id> canvas;
    if (pinch->picture) {
        if (panels.layout.panels.contains(view) && panels.layout.panels.at(view).subview_mode != SubviewMode::Sheet)
            canvas = panels.control(view, SubviewImage);
    } else if (auto i = page_images.canvases.find(view); i != page_images.canvases.end()) {
        canvas = i->second;
    }
    if (event.phase == Up || event.phase == Cancel || !canvas || !scene().contains(*canvas) ||
        event.start.size() != 2 || event.current.size() != 2) {
        pinch.reset();
        return true;
    }
    const auto mid = [](auto p) { return Point{(p[0].x + p[1].x) * .5f, (p[0].y + p[1].y) * .5f}; };
    const auto dist = [](auto p) { return std::hypot(p[1].x - p[0].x, p[1].y - p[0].y); };
    if (dist(event.start) <= 0)
        return true;
    auto pose = pinch->start;
    auto apply = [&](const ui::Picture& image) {
        const auto rotation = [](auto pts) { return std::atan2(pts[1].y - pts[0].y, pts[1].x - pts[0].x); };
        auto angle = view && preferences_.liquid.rotate
                         ? (rotation(event.current) - rotation(event.start)) * 180. / std::numbers::pi
                         : 0.;
        const auto bounds = scene().bounds(*canvas);
        subview_navigation::adjust(pose, bounds, mid(event.start), mid(event.current),
                                   dist(event.current) / dist(event.start), angle, image ? 1. : .1);
        constrain(pose, bounds, image);
        scene().invalidate(*canvas);
    };
    if (pinch->picture) {
        apply({});
        auto& panel = panels.layout.panels.at(view);
        panel.zoom = pose.zoom;
        panel.pan = pose.pan;
        panel.rotation = pose.rotation;
        panels.changed = true;
        return true;
    }
    auto& r = xview.readers.at(pinch->view);
    auto item = page_images.cache.find(r.page);
    if (item != page_images.cache.end() && item->second.image) {
        apply(item->second.image);
        r.pose = pose;
    }
    return true;
}
}  // namespace retas::studio
