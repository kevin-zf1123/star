#include "app.hpp"
#include <SDL3/SDL_mouse.h>
#include <fstream>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>
#include <numbers>
namespace retas::studio {
namespace {
// A filled narrow nib with its vertex at the pen contact. The white keyline
// follows the two long edges so the hotspot is readable on dark artwork.
struct Nib {
    ui::Picture one, two;
    int x{}, y{};
};
const Nib& triangle(unsigned direction) {
    static const auto tips = [] {
        std::array<Nib, 4> out;
        constexpr int size = 14;
        for (unsigned k = 0; k < out.size(); ++k) {
            auto build = [&](int scale) -> ui::Picture {
                auto image = std::make_shared<ui::Image>(size * scale, size * scale);
                for (unsigned y = 0; y < image->height; ++y)
                    for (unsigned x = 0; x < image->width; ++x) {
                        int dark = 0, total = 0;
                        for (int j = 0; j < 4; ++j)
                            for (int i = 0; i < 4; ++i) {
                                double u = (x + (i + .5) * .25) / scale, v = (y + (j + .5) * .25) / scale;
                                u = (k & 1 ? size - u : u) - 2.5;
                                v = (k & 2 ? size - v : v) - 2.5;
                                const auto length = (u + v) * .7071067811865476;
                                const auto side = std::abs(u - v) * .7071067811865476;
                                const auto distance = std::max({side - .195 * length, length - 10.8, -length});
                                dark += distance <= 0;
                                total += distance <= .72;
                            }
                        auto* pixel = image->rgba.data() + (std::size_t(y) * image->width + x) * 4;
                        pixel[0] = pixel[1] = pixel[2] = total ? std::uint8_t(255 - 235 * dark / total) : 0;
                        pixel[3] = std::uint8_t((total * 255 + 8) / 16);
                    }
                return image;
            };
            out[k] = {build(1), build(2), k & 1 ? size - 3 : 2, k & 2 ? size - 3 : 2};
        }
        return out;
    }();
    return tips[direction & 3];
}
unsigned category(Tool tool) {
    switch (tool) {
    case Tool::Pen:
        return 0;
    case Tool::Mix:
    case Tool::Liquify:
    case Tool::Dot:
    case Tool::Clone:
    case Tool::Redraw:
    case Tool::Ink:
    case Tool::Pencil:
    case Tool::Brush:
        return 1;
    case Tool::Eraser:
        return 2;
    case Tool::Width:
    case Tool::Smooth:
    case Tool::Join:
    case Tool::Push:
        return 3;
    case Tool::SelectRegion:
    case Tool::Ruler:
    case Tool::Figure:
    case Tool::Comic:
    case Tool::Effects:
    case Tool::Gradient:
    case Tool::Curve:
    case Tool::Shape:
    case Tool::Line:
    case Tool::Polyline:
    case Tool::Wand:
    case Tool::Trace:
    case Tool::Dust:
    case Tool::Transform:
    case Tool::Rectangle:
        return 4;
    case Tool::FillRegion:
    case Tool::LayerPick:
    case Tool::Bucket:
    case Tool::Dropper:
        return 5;
    default:
        return 6;
    }
}
}  // namespace
void PenRate::sample(const ui::Event& e) {
    using enum ui::Input;
    if (e.device != ui::Device::Pen && e.device != ui::Device::Eraser)
        return;
    if (e.type == Down) {
        *this = {true, e.pointer};
        press_time = Clock::now();
    }
    if (!active || e.pointer != id)
        return;
    if (e.type == Cancel || e.type == Blur) {
        active = false;
        return;
    }
    if (e.type != Down && e.type != Move && e.type != PenAxis && e.type != Up)
        return;
    ++events;
    native_samples += e.pen_samples;
    native_batches += e.pen_batches;
    if (e.pen_vendor) {
        vendor = e.pen_vendor;
        product = e.pen_product;
    }
    if (e.pen_packet) {
        if (last_native && e.pen_packet > last_native + 1)
            skipped += e.pen_packet - last_native - 1;
        last_native = e.pen_packet;
    }
    if (e.pen_packet || e.input_age_ms > 0) {
        timed_delivery = true;
        max_input_age = std::max(max_input_age, e.input_age_ms);
    }
    if (!e.time_ns)
        ++missing;
    else if (e.time_ns == last)
        ++repeated;
    else if (e.time_ns < last)
        ++reversed;
    else {
        if (!count)
            first = e.time_ns;
        else
            widest = std::max(widest, e.time_ns - last);
        ++count;
        last = e.time_ns;
    }
    if (e.type == Up)
        active = false;
}
void App::finish_pen_trace(const StrokeQueue::Update& update) {
    if (!reporting_pen || !pen_rate.events)
        return;
    auto& p = pen_rate;
    p.original = submitted_packets;
    p.raw_packets = p.last_native;
    p.consumed = update.packets;
    p.inserted = update.inserted;
    p.max_stamp = update.max_batch_ms;
    p.max_queue = update.max_queue_ms;
    std::move_backward(pen_reports.begin(), pen_reports.end() - 1, pen_reports.end());
    pen_reports.front() = p;
    pen_report = 0;
    trace_completed = p;
}
void App::frame_presented() {
    if (motion && displaying_exposure) {
        if (playback_probe.active)
            playback_probe.presented(*displaying_exposure, displayed_exposure, clip.frames.size());
        displayed_exposure = displaying_exposure;
        displaying_exposure.reset();
    }
    auto submitted = std::exchange(submitted_ink, {});
    if (!submitted)
        return;
    auto now = Clock::now();
    auto record = [&](PenRate& p) {
        if (p.presentations)
            p.max_gap = std::max(p.max_gap, std::chrono::duration<double, std::milli>(now - p.last_present).count());
        if (submitted->packet != Clock::time_point{}) {
            if (!p.ink_frames++)
                p.first_ink_ms = std::chrono::duration<double, std::milli>(now - p.press_time).count();
            p.max_ink_ms =
                std::max(p.max_ink_ms, std::chrono::duration<double, std::milli>(now - submitted->packet).count());
            if (p.ink_received == submitted->packet)
                p.ink_received = {};
        }
        if (!p.presentations)
            p.first_present = now;
        p.last_present = now;
        ++p.presentations;
        p.max_drawable = std::max(p.max_drawable, window->drawable_wait_ms());
        p.max_submit = std::max(p.max_submit, std::chrono::duration<double, std::milli>(now - presenting).count());
    };
    if (!trace_completed || submitted->contact != trace_completed->press_time) {
        if (pen_rate.press_time == submitted->contact)
            record(pen_rate);
        return;
    }
    record(*trace_completed);
    if (!submitted->ended)
        return;
    auto p = *trace_completed;
    trace_completed.reset();
    pen_reports.front() = p;
    if (!opts.trace_input || opts.settings.empty())
        return;
    // Opt-in development build only. Counts and delays, never coordinates,
    // pressure samples, text, file names or artwork.
    std::error_code ec;
    auto file = opts.settings.parent_path() / "pen-timing.csv";
    fs::create_directories(file.parent_path(), ec);
    const bool header = !fs::exists(file, ec);
    std::ofstream log(file, std::ios::app);
    if (header)
        log << "vendor,appkit,dispatched,unique_time,enqueued,consumed,inserted,gaps,hz,longest_gap_ms,max_"
               "delivery_ms,max_queue_ms,max_work_ms,frames,max_interval_ms,max_submit_ms,max_drawable_ms,"
               "fullscreen,maximized,window_width,window_height,scale\n";
    const auto surface = scene().contains(Canvas) ? scene().surface_of(Canvas) : 0;
    const auto viewport = scene().viewport(surface);
    log << p.vendor << ',' << p.raw_packets << ',' << p.events << ',' << p.count << ',' << p.original << ','
        << p.consumed << ',' << p.inserted << ',' << p.skipped << ',' << p.hz() << ',' << double(p.widest) / 1e6 << ','
        << p.max_input_age << ',' << p.max_queue << ',' << p.max_stamp << ',' << p.presentations << ',' << p.max_gap
        << ',' << p.max_submit << ',' << p.max_drawable << ',' << window->fullscreen() << ',' << window->maximized()
        << ',' << viewport.w << ',' << viewport.h << ',' << window->surface_scale(surface) << '\n';
}
std::string PenRate::describe() const {
    if (!events)
        return tr("pen.no_input");
    char rates[112] = "— / —  ·  —", events_text[32] = "—";
    if (event_hz())
        std::snprintf(events_text, sizeof(events_text), "%.1f", event_hz());
    if (hz())
        std::snprintf(rates, sizeof(rates), "%s / %.1f Hz  ·  %.2f ms", events_text, hz(), double(widest) / 1e6);
    return std::string(rates) + "     " + tr("pen.queue") + " " + std::to_string(original) + " / " +
           std::to_string(consumed) + "   " + tr("pen.extra") + " " + std::to_string(inserted);
}
void App::trackpad(const ui::Event& e) {
    using enum ui::Input;
    if (dialog || gesture || dragging || helper_drag || paper.empty() || scene().modal() || opening.valid() ||
        (!motion && (xview.open || !project.active_id() || project.blank())))
        return;
    if (motion) {
        motion_tap.reset();
        space_playback.reset();
    }
    if (e.type == Magnify && preferences_.trackpad_zoom && std::isfinite(e.wheel.y) && e.wheel.y > 0)
        zoom_at(e.position, e.wheel.y);
    else if (e.type == Rotate && preferences_.trackpad_rotate && std::isfinite(e.rotation))
        rotate(angle + e.rotation);
    else if (e.type == Pan && preferences_.trackpad_pan) {
        pan.x += e.wheel.x;
        pan.y += e.wheel.y;
    } else if (e.type == SmartMagnify && preferences_.trackpad_zoom) {
        if (liquid.before_fit && zoom == 1 && angle == 0 && pan.x == 0 && pan.y == 0) {
            auto pose = *liquid.before_fit;
            liquid.before_fit.reset();
            zoom = pose.zoom;
            pan = pose.pan;
            set_view_angle(pose.angle);
        } else {
            liquid.before_fit = CanvasPose{zoom, angle, pan};
            zoom = 1;
            pan = {};
            set_view_angle(0);
        }
    } else if (e.type == Swipe && preferences_.trackpad_swipe && e.wheel.x != 0) {
        if (motion)
            motion_step(e.wheel.x > 0 ? -1 : 1, false);
        else
            step(e.wheel.x > 0 ? -1 : 1);
        return;
    } else
        return;
    if (!motion)
        position_paper(canvas_view);
    scene().invalidate(Canvas);
    redraw(NavigatorImage);
}
Tool App::cursor_tool() const {
    if (gesture || helper_drag || dragging)
        return effective_tool;
    if (pointer_event.device == ui::Device::Eraser)
        return keys.target(Tool::Eraser);
    const auto* rule = modifier_rule(contact_modifiers(pointer_event.modifiers));
    if (rule)
        if (auto temporary = native_tool(rule->action))
            return keys.target(*temporary, rule->target);
    auto current = keys.target(options.tool);
    if (transparent_ink &&
        (current == Tool::Pen || current == Tool::Ink || current == Tool::Brush || current == Tool::Pencil))
        return keys.target(Tool::Eraser);
    return current;
}
bool App::cursor_blocked(Tool t) const {
    if (gesture || dragging || helper_drag || free_transform || canvas_size || hover_picker || t == Tool::Hand ||
        t == Tool::Rotate || t == Tool::Zoom || t == Tool::Dropper)
        return false;
    auto owner = options.tool;
    std::string_view subtool;
    if (pointer_event.device == ui::Device::Eraser)
        owner = Tool::Eraser;
    else if (const auto* rule = modifier_rule(contact_modifiers(pointer_event.modifiers))) {
        if (rule->action == DragZoom || rule->action == DragRotate || rule->action == BrushSize)
            return false;
        if (auto temporary = native_tool(rule->action)) {
            owner = *temporary;
            subtool = rule->target;
        }
    } else if (transparent_ink && t == keys.target(Tool::Eraser))
        owner = Tool::Eraser;
    auto* preset = keys.slot(subtool.empty() ? keys.current(owner) : subtool);
    if (preset && preset->target() == t)
        return !supports(*preset);
    return !supports_output(t);
}
float App::cursor_size(Tool t) {
    if (!project.active_id() || paper.empty())
        return 0;
    auto& d = project.active().document->data;
    double scale = paper.w / d.base.width();
    auto current = options;
    if (gesture || dragging || helper_drag)
        keys.contact(contact_subtool, current, t);
    else {
        auto group = options.tool;
        std::string_view id;
        if (pointer_event.device == ui::Device::Eraser)
            group = Tool::Eraser;
        else if (auto r = modifier_rule(contact_modifiers(pointer_event.modifiers)); r && native_tool(r->action)) {
            group = *native_tool(r->action);
            id = r->target;
        } else if (transparent_ink && t == keys.target(Tool::Eraser) &&
                   (keys.target(group) == Tool::Ink || keys.target(group) == Tool::Pen ||
                    keys.target(group) == Tool::Brush || keys.target(group) == Tool::Pencil))
            group = Tool::Eraser;
        if (id.empty())
            id = keys.current(group);
        if (auto* active = keys.slot(id); active && active->target() == t)
            keys.contact(id, current, group);
        else
            current.physical_width = keys.size_unit(group).value_or(options.physical_width);
    }
    if (line_correction(t)) {
        auto source = keys.current(options.tool);
        if (gesture || helper_drag || dragging)
            source = contact_subtool;
        else if (auto r = modifier_rule(contact_modifiers(pointer_event.modifiers)); r && native_tool(r->action)) {
            source = r->target.empty() ? keys.current(*native_tool(r->action)) : std::string_view(r->target);
        }
        if (auto* slot = keys.slot(source); slot && slot->target() == t) {
            const auto& cfg = slot->options;
            if (cfg.process.input != Form::Brush)
                return 1;
            auto diameter = [&](double mm, double px, bool fixed) {
                const auto value = current.physical_width ? mm * owner_dpi() / 25.4 : px;
                return float(std::max(1., std::round(std::round(value) * (fixed ? 1. : scale))));
            };
            if (t == Tool::Push)
                return diameter(2. * cfg.push.area_mm, 2. * cfg.push.area_px, cfg.push.sync_view_scale);
            if (t == Tool::Smooth)
                return diameter(cfg.smooth.pen_width_mm, cfg.smooth.pen_width_px, cfg.smooth.sync_view_scale);
            const auto& range = t == Tool::Join ? cfg.joint.range : cfg.width.range;
            return diameter(range.pen_width_mm, range.pen_width_px, range.sync_view_scale);
        }
    }
    if (t >= Tool::Mix) {
        auto source = keys.current(options.tool);
        if (gesture || helper_drag || dragging) {
            if (!contact_subtool.empty())
                source = contact_subtool;
        } else if (auto r = modifier_rule(contact_modifiers(pointer_event.modifiers)); r && !r->target.empty())
            source = r->target;
        if (auto* slot = keys.slot(source); slot && slot->target() == t) {
            const auto& cfg = slot->options.process;
            if (cfg.input != Form::Brush)
                return 1;
            const auto size = current.physical_width ? cfg.millimeters * owner_dpi() / 25.4 : cfg.diameter;
            return float(std::max(1., size * scale));
        }
    }
    if (t == Tool::Ink && current.ink_style) {
        const auto& style = *current.ink_style;
        double diameter = style.pixels(owner_dpi(), scale) * scale;
        if (preferences_.cursors.dynamics == 2 && (gesture || preferences_.cursors.hover) &&
            (pointer_event.device == ui::Device::Pen || pointer_event.device == ui::Device::Eraser)) {
            auto driver = style.control(brush::Channel::Size);
            driver.flags &= ~128u;
            auto p = tablet_pressure(pointer_event);
            std::uint32_t rng = 0;
            diameter = driver.apply(diameter, p,
                                    1 - std::max(std::abs(pointer_event.tilt_x), std::abs(pointer_event.tilt_y)) / 90.,
                                    0, rng);
        }
        return float(std::max(1., diameter));
    }
    auto size = tool_size(t, current, keys);
    size.metric = current.physical_width;
    const bool fixed =
        (t == Tool::Push && current.push.sync_view_scale) || (t == Tool::Eraser && current.eraser.sync_view_scale) ||
        (t == Tool::Join && keys.joint.range.sync_view_scale) || (t == Tool::Smooth && keys.smooth.sync_view_scale) ||
        (t == Tool::Width && current.width.range.sync_view_scale);
    double px = size ? size.at_dpi(owner_dpi()) : 1;
    if (t == Tool::Push)
        px *= 2;
    auto& pref = preferences_.cursors;
    if (pref.dynamics == 2 && (gesture || helper_drag || pref.hover) &&
        (pointer_event.device == ui::Device::Pen || pointer_event.device == ui::Device::Eraser) &&
        ((t == Tool::Pen && current.pen.pressure) || (t == Tool::Eraser && current.eraser.pressure_on) ||
         (t == Tool::Brush && current.brush.pressure_on)))
        px *= tablet_pressure(pointer_event);
    return float(std::max(1., std::round(std::round(px) * (fixed ? 1. : scale))));
}
struct App::ResizePointers {
    using Pointer = std::unique_ptr<SDL_Cursor, decltype(&SDL_DestroyCursor)>;
    Pointer horizontal{nullptr, SDL_DestroyCursor}, vertical{nullptr, SDL_DestroyCursor};
    Pointer down_right{nullptr, SDL_DestroyCursor}, up_right{nullptr, SDL_DestroyCursor};
};
void App::resize_input(ui::Id control, ui::Id view, const ui::Event& e) {
    using enum ui::Input;
    if (e.type == Leave || e.type == Cancel || e.type == Blur || e.device == ui::Device::Touch) {
        if (resize_hover && resize_hover->control == control)
            resize_hover.reset();
    } else if (e.type == Enter || e.type == Move || e.type == Down || e.type == Up || e.type == PenAxis) {
        resize_hover = ResizeHover{control, view, e.surface, e.position, e.device, e.modifiers};
    }
}
std::optional<App::ResizeArrow> App::resize_direction() {
    if (!resize_hover || dialog || hover_picker || liquid.ring)
        return {};
    auto& s = scene();
    const auto& h = *resize_hover;
    if (!s.contains(h.control) || s.popup() || (s.modal() && (!popup_view || h.view != popup_view)))
        return {};
    if (auto handle = liquid.handles.find(h.view);
        panels.layout.liquid && handle != liquid.handles.end() && handle->second == h.control) {
        if (!liquid.poses.contains(h.view))
            return {};
        const auto& pose = liquid.poses.at(h.view);
        if (s.captured()) {
            if (!liquid.contact || liquid.contact->view != h.view || !liquid.contact->resize ||
                s.captured() != h.control)
                return {};
        } else if (s.surface_of(h.control) != h.surface || s.hit(h.at, h.surface) != h.control ||
                   !pose.size_handle(h.at))
            return {};
        const auto centre = pose.contour.circles.front().center;
        const float dx = h.at.x - centre.x, dy = h.at.y - centre.y;
        constexpr float tangent = .41421356f;  // tan(22.5 degrees)
        if (std::abs(dy) <= std::abs(dx) * tangent)
            return ui::Axis::Horizontal;
        if (std::abs(dx) <= std::abs(dy) * tangent)
            return ui::Axis::Vertical;
        return ResizeArrow{dx * dy >= 0 ? ui::Axis::Horizontal : ui::Axis::Vertical, true};
    }
    if (s.captured()) {
        if (s.captured() != h.control)
            return {};
        if (h.view) {
            if (!grid_drag || !grid_drag->edge || grid_drag->control != h.control ||
                !panels.layout.panels.contains(h.view))
                return {};
            return panels.layout.panels.at(h.view).vertical ? ui::Axis::Vertical : ui::Axis::Horizontal;
        }
        if (!panels.drag || panels.drag->kind != Grip::Split)
            return {};
    } else if (s.surface_of(h.control) != h.surface || s.hit(h.at, h.surface) != h.control)
        return {};
    if (h.view)
        return timeline_resize_direction(h);
    for (const auto& [node, handle] : panels.split_handles)
        if (handle == h.control)
            return panels.display.state().nodes.at(node).axis;
    return {};
}
void App::set_resize_cursor(std::optional<ResizeArrow> direction) {
    if (!direction) {
        if (resize_cursor)
            SDL_SetCursor(SDL_GetDefaultCursor());
        resize_cursor.reset();
        return;
    }
    if (!resize_pointers)
        resize_pointers = std::make_shared<ResizePointers>();
    const bool across = direction->axis == ui::Axis::Horizontal;
    auto& pointer = direction->diagonal ? (across ? resize_pointers->down_right : resize_pointers->up_right)
                                        : (across ? resize_pointers->horizontal : resize_pointers->vertical);
    if (!pointer) {
        auto shape = direction->diagonal ? (across ? SDL_SYSTEM_CURSOR_NWSE_RESIZE : SDL_SYSTEM_CURSOR_NESW_RESIZE)
                                         : (across ? SDL_SYSTEM_CURSOR_EW_RESIZE : SDL_SYSTEM_CURSOR_NS_RESIZE);
        pointer.reset(SDL_CreateSystemCursor(shape));
    }
    window->pointer_visible(true);
    if (pointer && (SDL_GetCursor() == pointer.get() || SDL_SetCursor(pointer.get())))
        resize_cursor = direction;
    else if (resize_cursor)
        set_resize_cursor({});
}
void App::clear_cursor() {
    if (!window)
        return;
    resize_hover.reset();
    set_resize_cursor({});
    if (native_cursor)
        window->pointer_image({}, {}, 0, 0);
    native_cursor = false;
    window->pointer_visible(true);
    if (!cursor_area.empty() && scene().contains(Canvas)) {
        auto b = scene().bounds(Canvas);
        scene().invalidate(Canvas, {cursor_area.x - b.x, cursor_area.y - b.y, cursor_area.w, cursor_area.h});
    }
    cursor.reset();
    cursor_area = {};
}
void App::sync_cursor() {
    if (size_preview.until != Clock::time_point{} &&
        ((navigation != Navigation::Resize && Clock::now() >= size_preview.until) ||
         size_preview.drawing != project.active_id() || motion || xview.open || home.visible)) {
        size_preview.until = {};
        cursor_dirty = true;
        if (scene().contains(Canvas))
            scene().invalidate(Canvas);
    }
    if (auto axis = resize_direction()) {
        // A captured divider or trim handle keeps its direction even after
        // crossing a second panel or the artwork underneath it.
        if (cursor || native_cursor) {
            auto hover = resize_hover;
            clear_cursor();
            resize_hover = hover;
        }
        set_resize_cursor(axis);
        return;
    }
    set_resize_cursor({});
    if (!cursor)
        return;
    auto& s = scene();
    if (transform_owns_input(pointer_event) || !s.contains(Canvas) || s.modal() || s.popup() ||
        !canvas_input.contains(*cursor) || motion || xview.open ||
        (!s.captured() && s.hit(*cursor, s.surface_of(Canvas)) != Canvas)) {
        clear_cursor();
        return;
    }
    auto t = cursor_tool();
    auto style = preferences_.cursors.shape[category(t)];
    const bool sizing = size_preview.until != Clock::time_point{} || navigation == Navigation::Resize;
    const bool blocked = !sizing && cursor_blocked(t);
    if (!sizing && !blocked && preferences_.cursors.platform && style == CursorShape::Arrow &&
        !(preferences_.cursors.hide_drawing && (gesture || helper_drag))) {
        const auto& tip = triangle(preferences_.cursors.direction);
        window->pointer_visible(true);
        if (window->pointer_image(tip.one, tip.two, tip.x, tip.y)) {
            if (!native_cursor && !cursor_area.empty()) {
                auto b = s.bounds(Canvas);
                s.invalidate(Canvas, {cursor_area.x - b.x, cursor_area.y - b.y, cursor_area.w, cursor_area.h});
            }
            native_cursor = true;
            cursor_dirty = false;
            cursor_area = {cursor->x - tip.x, cursor->y - tip.y, float(tip.one->width), float(tip.one->height)};
            return;
        }
    }
    if (native_cursor) {
        window->pointer_image({}, {}, 0, 0);
        native_cursor = false;
    }
    window->pointer_visible(false);
    // If the system cursor is unavailable, a move and its ink often
    // arrive on adjacent event-loop turns. Sending a cursor-only frame
    // first can occupy the next display interval. Paint them together
    // as soon as the worker publishes a patch, without delaying input.
    if (gesture && computed_packets < submitted_packets && !s.dirty(s.surface_of(Canvas)) &&
        (t == Tool::Pen || t == Tool::Ink || t == Tool::Eraser || t == Tool::Brush || t == Tool::Pencil))
        return;
    float extent = !blocked && style >= CursorShape::Size ? std::max(23.f, cursor_size(t) * .5f + 6) : 23;
    if (sizing)
        extent = std::max(extent,
                          104.f + float(size_preview.width * paper.w / project.active().document->data.base.width()));
    ui::Rect next{cursor->x - extent, cursor->y - extent, extent * 2, extent * 2};
    if (next == cursor_area && !cursor_dirty)
        return;
    auto b = s.bounds(Canvas);
    for (auto r : {cursor_area, next})
        if (!r.empty())
            s.invalidate(Canvas, {r.x - b.x, r.y - b.y, r.w, r.h});
    cursor_area = next;
    cursor_dirty = false;
}
void App::paint_cursor(ui::Painter& p) {
    using enum CursorShape;
    if (paint_size_preview(p))
        return;
    if (native_cursor || !cursor || !canvas_input.contains(*cursor) || motion || xview.open ||
        navigation == Navigation::Resize)
        return;
    const auto& pref = preferences_.cursors;
    if (pref.hide_drawing && (gesture || helper_drag))
        return;
    auto t = cursor_tool();
    if (cursor_blocked(t)) {
        const auto at = *cursor;
        // A contrasting keyline keeps the prohibition mark visible on ink
        // and paper, including when the normal pointer is a platform arrow.
        for (int pass : {0, 1}) {
            auto c = ui::Color::rgb(pass ? 0x24272e : 0xffffff);
            const float r = pass ? 10.f : 11.f;
            p.box({at.x - r, at.y - r, 2 * r, 2 * r}, {0, 0, 0, 0}, r, c, pass ? 2.f : 4.f);
            p.line({at.x - 6.4f, at.y - 6.4f}, {at.x + 6.4f, at.y + 6.4f}, c, pass ? 2.f : 4.f);
        }
        return;
    }
    auto style = pref.shape[category(t)];
    if (style == Hidden)
        return;
    auto at = *cursor;
    auto white = ui::Color::rgb(0xffffff), black = ui::Color::rgb(0x10141c);
    auto line = [&](float x, float y, float xx, float yy) {
        ui::Point a{at.x + x, at.y + y}, b{at.x + xx, at.y + yy};
        p.line(a, b, white, 2.6f);
        p.line(a, b, black, 1.15f);
    };
    auto dot = [&](float d) {
        p.box({at.x - d * .5f - 1, at.y - d * .5f - 1, d + 2, d + 2}, white, d);
        p.box({at.x - d * .5f, at.y - d * .5f, d, d}, black, d * .5f);
    };
    auto ring = [&](float d, bool square) {
        for (float pad : {2.f, 0.f}) {
            float r = d * .5f + pad * .5f;
            p.box({at.x - r, at.y - r, 2 * r, 2 * r}, {0, 0, 0, 0}, square ? 0 : r, pad ? white : black, 1);
        }
    };
    auto cross = [&] {
        for (float s : {-1.f, 1.f}) {
            line(3 * s, 0, 9 * s, 0);
            line(0, 3 * s, 0, 9 * s);
        }
    };
    if (style >= Size) {
        auto d = cursor_size(t);
        if (style < Tip || !paint_brush_tip(p, at, d, t, false))
            ring(d, style >= Tip && t == Tool::Eraser && options.eraser.pattern_raw != 1);
        if (d < 6 && pref.tiny == 1)
            dot(2);
        if (d < 6 && pref.tiny == 2)
            cross();
        if (pref.dynamics && (gesture || helper_drag || pref.hover)) {
            auto a = std::atan2(pointer_event.tilt_y, pointer_event.tilt_x);
            if (std::hypot(pointer_event.tilt_x, pointer_event.tilt_y) > 0)
                line(.3f * d * std::cos(a), .3f * d * std::sin(a), .5f * d * std::cos(a), .5f * d * std::sin(a));
        }
        constexpr CursorShape centers[]{Hidden, ToolIcon, Cross, Arrow, Dot, Pinpoint};
        style = centers[(unsigned(style) - unsigned(Size)) % 6];
    }
    switch (style) {
    case ToolIcon:
        glyph(p, {at.x - 9, at.y - 9, 20, 20}, symbol(t), white, 19);
        glyph(p, {at.x - 10, at.y - 10, 20, 20}, symbol(t), black, 19);
        break;
    case Cross:
        cross();
        break;
    case Target:
        ring(12, false);
        dot(2);
        break;
    case Pinpoint:
        dot(1);
        break;
    case Dot:
        dot(3);
        break;
    case Arrow: {
        const auto& tip = triangle(pref.direction);
        p.image({at.x - tip.x, at.y - tip.y, float(tip.one->width), float(tip.one->height)}, tip.two);
        break;
    }
    default:
        break;
    }
}
}  // namespace retas::studio
