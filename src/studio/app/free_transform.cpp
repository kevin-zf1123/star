#include "app.hpp"
#include "../project/movement.hpp"
#include "../render/lettering.hpp"
#include "retas/brush/engine.hpp"
#include "retas/numeric.hpp"
#include "retas/capacity.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio {
namespace {
using Point = ContinuousViewPoint;
using Handle = TransformBox::Handle;
using DragMode = TransformBox::Mode;
using Screen = ui::Point;
constexpr ui::Id bar = 24300;
constexpr float control_height = 40;
constexpr float touch_radius = 22;
float ring_radius(const std::array<Screen, 11>& points) {
    return std::hypot(points[0].x - points[10].x, points[0].y - points[10].y);
}

Homography source_area(Rect b) {
    return Homography::translate(b.x, b.y) * Homography::scale(b.width, b.height);
}
void straight(std::uint8_t* to, PreviewPixel p) {
    if (!p.a)
        return;
    const auto ink = [p](unsigned channel) {
        return std::uint8_t(255 - (std::min(255 - channel, unsigned(p.a)) * 255 + p.a / 2) / p.a);
    };
    to[0] = ink(p.r);
    to[1] = ink(p.g);
    to[2] = ink(p.b);
    to[3] = p.a;
}
}  // namespace
TransformPreview preview_art(DocumentData frozen, RegionSelection region, ArtTargets targets, bool antialias,
                             std::optional<PreviewPixel> paper, std::stop_token stop) {
    auto check = [&] {
        if (stop.stop_requested())
            throw std::runtime_error("transform.cancelled");
    };
    check();
    TransformPreview result;
    result.hull = TransformBox::outline(region);
    if (result.hull.empty())
        throw std::invalid_argument("selection.first");
    const auto bounds = region.document_bounds();
    int l = std::max(0, bounds.x), t = std::max(0, bounds.y);
    int r = int(std::min<std::int64_t>(frozen.base.width(), std::int64_t(bounds.x) + bounds.width));
    int b = int(std::min<std::int64_t>(frozen.base.height(), std::int64_t(bounds.y) + bounds.height));
    if (r <= l || b <= t)
        throw std::invalid_argument("transform.outside");
    if (auto resolved = lettering::worker_copy(frozen))
        frozen = std::move(*resolved);
    auto source = frozen;
    bool whole_ink = false;
    std::vector<std::pair<std::size_t, std::size_t>> masked;
    for (std::size_t n = 0; n < source.layers.size(); ++n) {
        auto& owner = source.layers[n];
        const auto entry = targets.find(n);
        if (entry == targets.end()) {
            owner.common.flags[1] = false;
            continue;
        }
        const bool by_line = !(region.vector_flags & 1u) && (owner.family == 0x22100000 || owner.family == 0x24400000);
        if (by_line) {
            auto area = split_line_preview(source.base, owner, frozen.layers[n], entry->second, region, stop);
            if (area.width > 0 && area.height > 0) {
                whole_ink = true;
                l = std::min(l, area.x);
                t = std::min(t, area.y);
                r = std::max(r, area.x + area.width);
                b = std::max(b, area.y + area.height);
            }
        }
        for (std::size_t i = 0; i < owner.planes.size(); ++i) {
            if (std::ranges::find(entry->second, i) == entry->second.end())
                owner.planes[i].common.flags[1] = false;
            else if (!by_line || owner.planes[i].raster) {
                frozen.layers[n].planes[i].common.flags[1] = false;
                masked.emplace_back(n, i);
            }
        }
    }
    check();
    const int w = r - l, h = b - t;
    result.bounds = {l, t, w, h};
    if (whole_ink) {
        brush::synchronize_vectors(source);
        brush::synchronize_vectors(frozen);
    }
    PreviewOptions options;
    options.drawing_vector_antialias = antialias;
    PreviewScene front(source, nullptr, {}, options);
    PreviewScene rest(frozen, nullptr, {}, options);
    // Only whole vector strokes can reach beyond the selection bitmap.
    // A checked raster stays on the original sheet outside the bitmap.
    std::optional<PreviewScene> outside_front, outside_rest;
    if (whole_ink && !masked.empty()) {
        for (auto [i, j] : masked) {
            source.layers[i].planes[j].common.flags[1] = false;
            frozen.layers[i].planes[j].common.flags[1] = true;
        }
        outside_front.emplace(source, nullptr, nullptr, options);
        outside_rest.emplace(frozen, nullptr, nullptr, options);
    }
    auto patch = std::make_shared<ui::Image>(w, h);
    auto background = std::make_shared<ui::Image>(w, h);
    auto mask = std::make_shared<ui::Image>(w, h);
    patch->color_space = background->color_space = 1;
    for (int row = 0; row < h; row += Raster::tile_side) {
        check();
        const int rows = std::min(h - row, Raster::tile_side);
        const Rect band{l, t + row, w, rows};
        const auto ink = front.render_layers(band);
        const auto other = rest.render_layers(band);
        std::optional<PreviewImage> extended;
        std::vector<std::uint8_t> backing;
        if (outside_front) {
            extended = outside_front->render_layers(band);
            backing.resize(std::size_t(w) * rows * 4);
            display_rgba(outside_rest->render_layers(band).pixels(), backing, paper);
        }
        const auto offset = std::size_t(row) * w;
        display_rgba(other.pixels(), std::span(background->rgba).subspan(4 * offset, 4 * std::size_t(rows) * w), paper);
        for (int y = 0; y < rows; ++y) {
            check();
            for (int x = 0; x < w; ++x) {
                const auto index = std::size_t(y) * w + x, at = 4 * (offset + index);
                const bool selected = region.contains_document(l + x, t + row + y);
                const auto pixel = (!selected && extended ? *extended : ink).pixels()[index];
                if (!selected && extended)
                    std::copy_n(backing.data() + 4 * index, 4, background->rgba.data() + at);
                if ((!selected && !whole_ink) || !pixel.a)
                    background->rgba[at + 3] = 0;
                if (!selected && !whole_ink)
                    continue;
                if (selected)
                    mask->rgba[at + 3] = 255;
                straight(patch->rgba.data() + at, pixel);
            }
        }
    }
    result.source = std::move(patch);
    result.background = std::move(background);
    result.mask = std::move(mask);
    return result;
}
namespace {
Screen midpoint(Screen p, Screen q) {
    return {(p.x + q.x) / 2, (p.y + q.y) / 2};
}
bool inside(const Quadrilateral& corners, Point at) {
    for (unsigned i = 0; i < 4; ++i) {
        auto p = corners[i], q = corners[(i + 1) % 4];
        if ((q.x - p.x) * (at.y - p.y) < (q.y - p.y) * (at.x - p.x))
            return false;
    }
    return true;
}
}  // namespace

Homography App::transform_view() const {
    const double factor = paper.w / project.active().document->data.base.width();
    auto origin = paper_transform.map({paper.x, paper.y});
    return {{paper_transform.x.x * factor, paper_transform.y.x * factor, origin.x, paper_transform.x.y * factor,
             paper_transform.y.y * factor, origin.y, 0, 0, 1}};
}

void App::begin_transform(bool references, std::optional<ReferenceTarget> target) {
    if (!project.active_id() || (!references && (project.blank() || !project.editable() || !artwork_visible())) ||
        !scene().contains(Canvas) || paper.empty() || motion || playing || in_light_page() || alignment ||
        home.visible || file_view.open || xview.open || opening.valid() || gesture || releasing()) {
        message(tr("transform.unavailable"));
        return;
    }
    if (free_transform && free_transform->committing)
        return;
    cancel_transform();
    cancel();
    auto& doc = *project.active().document;
    TransformSession session;
    session.serial = project_serial;
    session.drawing = project.key(project.active_id());
    session.selection = doc.region_selection_generation();
    session.layer = doc.data.current_layer;
    session.was_hidden = light_hidden;
    try {
        if (references) {
            const auto targets = placement_targets();
            if (targets.empty())
                throw std::invalid_argument("transform.no_reference");
            auto selected = targets.front().first;
            for (const auto& [option, name] : targets) {
                if (target && option == *target) {
                    selected = option;
                    break;
                }
                if (target || selected.kind == ReferenceTarget::Kind::LightTable)
                    continue;
                if ((option.kind == ReferenceTarget::Kind::Video && option.id == media_selection) ||
                    (option.kind == ReferenceTarget::Kind::Image && option.id == project.active_id() &&
                     option.layer == std::size_t(doc.data.current_layer))) {
                    selected = option;
                    break;
                }
            }
            if (target && selected != *target)
                throw std::invalid_argument("transform.no_reference");
            if (selected.kind == ReferenceTarget::Kind::LightTable) {
                session.lights = reference_group();
                session.placed = session.lights;
                session.light = project.light_revision();
            } else
                prepare_placement(session, selected);
            // Place the proxy in the visible workspace even on a panned or
            // rotated canvas. Its size is independent of the reference paper.
            const auto inverse = transform_view().inverse();
            const auto box = canvas_input;
            auto c = inverse.map({box.x + box.w / 2, box.y + box.h / 2});
            const double scale = paper.w / doc.data.base.width();
            // Fit the whole circumcircle, including room to grab the lower
            // rim above the tool strip on a short landscape canvas.
            const double diameter =
                std::min(.46 * std::min(box.w, box.h),
                         std::max(.28 * box.h, double(box.h) - 2 * (control_height + 5 + touch_radius)));
            const double unit = diameter / (scale * std::hypot(box.w, box.h));
            const double w = box.w * unit, h = box.h * unit;
            if (session.placement) {
                auto center = (transform_view() * session.placement->base).map({.5, .5});
                const double radius = diameter / 2 + 8;
                if (box.w > radius * 2 && box.h > radius * 2 + control_height) {
                    center.x = std::clamp(center.x, box.x + radius, box.x + box.w - radius);
                    center.y = std::clamp(center.y, box.y + radius, box.y + box.h - radius - control_height);
                    c = inverse.map(center);
                }
            }
            session.original = TransformBox::rectangle(c.x - w / 2, c.y - h / 2, w, h);
            for (const auto& row : session.lights)
                if (row.visible)
                    request(row.id, true);
            if (!session.placement)
                light_hidden = false;
            composition.clear();
        } else {
            session.area = transform_area();
            session.keep_selection = whole_transform || !doc.region_selection.active();
            const auto& area = session.area;
            if (!area.active())
                throw std::invalid_argument("selection.first");
            if (checked_art().empty())
                session.targets[std::size_t(session.layer)] = transform_planes(doc.data);
            else
                session.targets = selected_art(doc.data, checked_art(), ArtUse::Transform);
            if (session.targets.empty())
                throw std::invalid_argument("transform.locked");
            const auto& owner = doc.data.layers.at(session.layer);
            session.plane = owner.current_plane;
            const auto b = area.document_bounds();
            session.original = TransformBox::rectangle(b.x, b.y, b.width, b.height);
            const auto found = cache.find(session.drawing.id);
            auto background = found == cache.end() ? std::optional<PreviewPixel>{} : found->second.background;
            TransformJob job{session.stop.get_token()};
            job.prepare = std::async(std::launch::async, preview_art, doc.data, area, session.targets,
                                     preferences_.canvas_antialias, background, job.token);
            transform_jobs.push_back(std::move(job));
            session.preparing = true;
            // Keep cancellation non-blocking. A separate job holds the future
            // until the last background read ends, even if the preview closes.
            std::map<std::size_t, Layer> vector_layers;
            for (const auto& [i, planes] : session.targets) {
                const auto& layer = doc.data.layers.at(i);
                if (std::ranges::any_of(planes, [&](auto j) { return !layer.planes.at(j).raster; }))
                    vector_layers.emplace(i, layer);
            }
            if (!vector_layers.empty()) {
                TransformJob lines{session.stop.get_token()};
                lines.line_plans = std::async(std::launch::async, prepare_line_transforms, doc.data.base,
                                              std::move(vector_layers), session.targets, area, lines.token)
                                       .share();
                session.line_plans = lines.line_plans;
                transform_jobs.push_back(std::move(lines));
            }
        }
        session.box = session.original;
        if (session.lighting()) {
            session.material_frame =
                session.placement && (layer_move_tool() || keys.target(options.tool) == Tool::Object);
            session.reset_flips();
            if (session.material_frame) {
                const auto values = reference_values(session);
                session.original.corners = values.corners;
                session.original.pivot = values.center;
                session.box = session.original;
            }
        }
        free_transform.emplace(std::move(session));
        clear_cursor();
        message(keys.hint(free_transform->material_frame ? "placement.help"
                          : references                   ? "transform.light_help"
                                                         : "transform.help"));
        scene().invalidate(Canvas);
        rebuild = true;
    } catch (const std::exception& ex) {
        message(tr(ex.what()));
    }
}

bool App::transform_current() const {
    if (!free_transform)
        return false;
    const auto& active = *free_transform;
    if (active.serial != project_serial || project.active_id() != active.drawing.id ||
        (project.blank() && !active.placement) || home.visible || motion || xview.open || file_view.open ||
        preview_source || paging_source)
        return false;
    if (active.material_frame && project.active().document->data.current_layer != active.layer)
        return false;
    if (active.placement)
        return project.current(active.drawing) && placement_current(*active.placement);
    if (active.lighting())
        return active.light == project.light_revision() && reference_group() == active.placed;
    if (!project.current(active.drawing) || !project.editable())
        return false;
    const auto& doc = *project.active().document;
    if (active.selection != doc.region_selection_generation() || doc.data.current_layer != active.layer ||
        doc.data.layers.at(active.layer).current_plane != active.plane)
        return false;
    try {
        if (checked_art().empty())
            return active.targets == ArtTargets{{std::size_t(active.layer), transform_planes(doc.data)}};
        return active.targets == selected_art(doc.data, checked_art(), ArtUse::Transform);
    } catch (const std::invalid_argument&) {
        return false;
    }
}
bool App::nudge_art(int x, int y) {
    if (!project.active_id() || !scene().contains(Canvas))
        return false;
    if (!free_transform) {
        if (keys.target(options.tool) != Tool::Transform || !has_edit_area() || !artwork_visible())
            return false;
        auto& doc = *project.active().document;
        if (keys.transform_mode == 3) {
            if (!doc.region_selection.active())
                return false;
            select_region(move_selection(doc.region_selection, doc.data.base.width(), doc.data.base.height(), x, y),
                          tr("selection.move_only"));
        } else {
            auto targets = selected_art(doc.data, checked_art(), ArtUse::Transform);
            if (targets.empty())
                return true;
            auto moved =
                transform_checked_art(doc.data, transform_area(), doc.region_selection, Homography::translate(x, y),
                                      targets, whole_transform || !doc.region_selection.active());
            publish_transform(doc, std::move(moved), tool_name(Tool::Transform));
        }
        refresh();
        return true;
    }
    auto& session = *free_transform;
    if (session.drag || session.two_finger || session.committing || session.preparing || !transform_current())
        return true;
    if (session.lighting() && !session.frame_only) {
        const auto c = reference_values(session).center;
        change_reference(x ? ReferenceChange::PositionX : ReferenceChange::PositionY,
                         movement::step(x ? c.x : c.y, x ? x : y), true);
        return true;
    }
    const auto pitch = movement::pitch(project.active().document->data, session.targets);
    const auto origin = session.box.corners[0];
    const Point at{movement::step(origin.x, x, pitch), movement::step(origin.y, y, pitch)};
    if (auto next = session.box.drag(Handle::Translate, origin, at, session.preview.hull, DragMode::Scale,
                                     session.frame_only)) {
        set_transform_box(*next);
        scene().invalidate(Canvas);
    }
    return true;
}
void App::set_transform_box(const TransformBox& next) {
    auto& session = *free_transform;
    if (session.committing)
        return;
    if (!session.lighting() && session.box.content != next.content) {
        if (session.calculating)
            session.calculating->request_stop();
        session.calculating.reset();
        session.staged = {};
        session.settle_after = Clock::now() + std::chrono::milliseconds(75);
    }
    if (session.placement && next.content != session.box.content) {
        const auto placement = next.content * session.placement->base;
        for (const auto point : Quadrilateral{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}}) {
            auto p = placement.project(point);
            if (!p || std::abs(p->x) > capacity::extent || std::abs(p->y) > capacity::extent)
                return;
        }
    } else if (session.lighting() && next.content != session.box.content) {
        if (session.serial != project_serial || session.drawing.id != project.active_id() ||
            session.light != project.light_revision())
            return;
        const auto& m = next.content.m;
        if (m[6] || m[7] || m[8] != 1)
            throw std::invalid_argument("align.bad_pose");
        auto placed = session.lights;
        const bool flip_x = session.flip_horizontal != session.lights.front().flip_x;
        const bool flip_y = session.flip_vertical != session.lights.front().flip_y;
        for (auto& ref : placed) {
            ref = ref.transformed(next.content);
            if (flip_x || flip_y) {
                // Keep the light-table mirror buttons in sync. Factor the
                // reflection out of the warp, since the renderer applies
                // these flags in the source drawing's coordinate system.
                const auto& paper = project.drawing(ref.id).document->data.base;
                ref.warp = ref.warp * Homography::translate(flip_x ? paper.width() : 0, flip_y ? paper.height() : 0) *
                           Homography::scale(flip_x ? -1 : 1, flip_y ? -1 : 1);
                ref.flip_x ^= flip_x;
                ref.flip_y ^= flip_y;
            }
        }
        if (project.configure_references(placed)) {
            session.light = project.light_revision();
            session.placed = std::move(placed);
            sync_light_fields(session.placed);
        }
    }
    const bool changed = session.box.content != next.content;
    if (changed)
        session.aligned_to.reset();
    session.box = next;
    if (session.lighting()) {
        if (changed && session.material_frame)
            session.box.corners = reference_values(session).corners;
        sync_reference_values();
    }
}
void App::cancel_transform() {
    if (!free_transform)
        return;
    if (free_transform->lighting()) {
        // Reference movement is live. Closing the overlay or losing capture
        // keeps the last visible placement, even without a final pointer-up.
        if (free_transform->placement && free_transform->box.content != free_transform->placement->applied &&
            transform_current()) {
            try {
                publish_placement();
            } catch (const std::exception& error) {
                message(tr(error.what()));
            }
        }
        const auto& session = *free_transform;
        if (!session.placement && session.serial == project_serial && session.drawing.id == project.active_id() &&
            session.light == project.light_revision() &&
            session.placed == (session.initial_lights.empty() ? session.lights : session.initial_lights))
            light_hidden = session.was_hidden;
        composition.clear();
    }
    if (free_transform->calculating)
        free_transform->calculating->request_stop();
    free_transform->stop.request_stop();
    free_transform.reset();
    selection_damage = {};
    if (window && scene().contains(Canvas))
        scene().invalidate(Canvas);
    rebuild = true;
}
void App::calculate_transform() {
    auto& active = *free_transform;
    if (active.calculating)
        return;
    std::stop_source source;
    TransformJob job{source.get_token()};
    if (active.staged.valid()) {
        job.render = std::move(active.staged);
    } else {
        const auto& doc = *project.active().document;
        job.render = std::async(std::launch::async, [data = doc.data, area = active.area, live = doc.region_selection,
                                                     h = active.box.content, targets = active.targets,
                                                     keep = active.keep_selection, stop = job.token,
                                                     plans = active.line_plans]() mutable {
            if (plans.valid())
                return transform_checked_art(std::move(data), area, live, h, targets, keep, stop, false, plans.get());
            return transform_checked_art(std::move(data), area, live, h, targets, keep, stop);
        });
    }
    transform_jobs.push_back(std::move(job));
    active.calculating = std::move(source);
    active.settle_after = {};
}
void App::accept_transform() {
    if (!free_transform)
        return;
    auto& active = *free_transform;
    if (active.drag || active.committing || active.preparing)
        return;
    if (!transform_current()) {
        cancel_transform();
        message(tr("transform.stale"));
        return;
    }
    if (active.box.content == Homography{}) {
        cancel_transform();
        return;
    }
    try {
        if (active.placement) {
            publish_placement();
            cancel_transform();
            return;
        }
        if (active.lighting()) {
            cancel_transform();
            light_hidden = false;
            refresh_light();
            message(tr("transform.applied_lights"));
            return;
        }
        calculate_transform();
        active.committing = true;
        rebuild = true;
        message(tr("transform.applying"));
    } catch (const std::exception& e) {
        message(tr(e.what()));
    }
}
void App::poll_transform() {
    if (free_transform && !transform_current()) {
        const auto& old = *free_transform;
        const bool same = old.serial == project_serial && project.active_id() == old.drawing.id && !project.blank() &&
                          !home.visible && !motion && !file_view.open && !xview.open && !preview_source &&
                          !paging_source && !opening.valid();
        if (same && old.lighting() && (keys.target(options.tool) == Tool::LightMove || layer_move_tool())) {
            // Changing the checked set or entering an exact value starts a
            // new placement using the poses that the panel now displays.
            cancel_transform();
            if (can_move_reference() && !alignment) {
                const auto target = layer_move_tool() ? layer_move_target() : std::optional<ReferenceTarget>{};
                if (!layer_move_tool() || target)
                    begin_transform(true, target);
            }
        } else if (same && old.temporary_edit && project.editable() && !gesture && !helper_drag && has_edit_area()) {
            auto box = old.box;
            const bool frame = old.frame_only, points = old.edit_points;
            const bool preserve = old.selection == project.active().document->region_selection_generation();
            begin_transform(false);
            if (free_transform && preserve) {
                free_transform->box = box;
                free_transform->frame_only = frame;
                free_transform->edit_points = points;
            }
        } else {
            cancel_transform();
            message(tr("transform.stale"));
        }
    } else if (free_transform && !gesture && !helper_drag) {
        free_transform->temporary_edit = false;
    }
    // Speculate once after a drag settles. Never publish until acceptance,
    // and never pile up calculations while the artist is moving a handle.
    if (auto& active = free_transform;
        active && !active->preparing && !active->committing && !active->drag && !active->temporary_edit &&
        !active->lighting() && !gesture && !helper_drag && active->settle_after != Clock::time_point{} &&
        Clock::now() >= active->settle_after && active->box.content != Homography{} &&
        std::ranges::none_of(transform_jobs, [](const auto& job) { return job.render.valid(); })) {
        try {
            calculate_transform();
        } catch (const std::exception&) {
            // If the worker could not be started, allow an explicit retry.
            active->settle_after = {};
        }
    }
    for (auto it = transform_jobs.begin(); it != transform_jobs.end();) {
        const auto ready = [](auto& job) {
            return !job.valid() || job.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
        };
        if (!ready(it->prepare) || !ready(it->render) || !ready(it->line_plans)) {
            ++it;
            continue;
        }
        auto job = std::move(*it);
        it = transform_jobs.erase(it);
        if (job.line_plans.valid() || job.token.stop_requested() || !free_transform)
            continue;
        if (job.render.valid()) {
            if (!free_transform->calculating || job.token != free_transform->calculating->get_token())
                continue;
            free_transform->calculating.reset();
            if (!free_transform->committing) {
                free_transform->staged = std::move(job.render);
                continue;
            }
        } else if (job.token != free_transform->stop.get_token())
            continue;
        try {
            if (job.prepare.valid()) {
                free_transform->preview = job.prepare.get();
                free_transform->preparing = false;
                if (scene().contains(Canvas))
                    scene().invalidate(Canvas);
                rebuild = true;
            } else {
                auto next = job.render.get();
                auto strokes_for_selection = std::move(next.strokes);
                const bool moved = next.changed;
                publish_transform(*project.active().document, std::move(next), tr("transform.free"));
                if (moved) {
                    auto& session = *free_transform;
                    session.preview.mask.reset();
                    applied_transform =
                        AppliedTransform{session.drawing, project.key(project.active_id()), std::move(session.preview),
                                         session.box.content, std::move(strokes_for_selection)};
                }
                const auto press = std::move(free_transform->after_commit);
                const auto save_request = free_transform->save_after;
                cancel_transform();
                strokes.discard_prepared();
                auto& data = project.active().document->data;
                if (data.current_layer >= 0 && data.layers.at(data.current_layer).family == 0x22100000)
                    request_shadow();
                refresh();
                message(tr("transform.applied"));
                using Save = TransformSession::Save;
                if (save_request == Save::All)
                    save_all();
                else if (save_request != Save::None)
                    save(save_request == Save::As);
                if (press) {
                    const auto serial = project_serial;
                    const auto id = project.active_id();
                    deferred.emplace_front([this, press = *press, serial, id] {
                        if (project_serial == serial && project.active_id() == id && scene().captured() == Canvas)
                            pointer(press);
                    });
                }
            }
        } catch (const std::exception& ex) {
            if (!free_transform || free_transform->preparing)
                cancel_transform();
            else {
                free_transform->committing = false;
                free_transform->after_commit.reset();
                free_transform->save_after = TransformSession::Save::None;
                rebuild = true;
            }
            message(tr(ex.what()));
        }
    }
}

std::array<Screen, 11> App::transform_handles() const {
    std::array<Screen, 11> out;
    const auto& box = free_transform->box;
    const auto view = transform_view();
    auto screen = [&](Point p) {
        auto q = view.map(p);
        return Screen{float(q.x), float(q.y)};
    };
    for (unsigned i = 0; i < 4; ++i)
        out[i] = screen(box.corners[i]);
    for (unsigned i = 0; i < 4; ++i)
        out[i + 4] = midpoint(out[i], out[(i + 1) % 4]);
    out[10] = screen(box.pivot);
    if (free_transform->ring()) {
        const auto radius = ring_radius(out);
        out[8] = {out[10].x, out[10].y - radius};
        out[9] = {out[10].x, out[10].y + radius};
        return out;
    }
    const auto center = midpoint(out[4], out[6]);
    for (unsigned i = 0; i < 2; ++i) {
        const auto a = out[i * 2], b = out[i * 2 + 1], base = out[4 + i * 2];
        float x = b.y - a.y, y = a.x - b.x;
        const float len = std::hypot(x, y);
        if ((base.x - center.x) * x + (base.y - center.y) * y < 0) {
            x = -x;
            y = -y;
        }
        out[8 + i] = len > 0 ? Screen{base.x + 36 * x / len, base.y + 36 * y / len} : base;
    }
    return out;
}
std::optional<Handle> App::transform_target(const ui::Event& e) const {
    if (!free_transform || paper.empty() || !project.active_id() || (project.blank() && !free_transform->placement))
        return {};
    const auto& active = *free_transform;
    const auto handles = transform_handles();
    float best = e.device == ui::Device::Touch ? touch_radius : 11.f;
    std::optional<Handle> target;
    for (unsigned i = 0; i < handles.size(); ++i) {
        if (active.ring() && (i == 8 || i == 9))
            continue;
        const auto d = std::hypot(handles[i].x - e.position.x, handles[i].y - e.position.y);
        if (d < best) {
            best = d;
            target = Handle(i);
        }
    }
    if (target)
        return target;
    if (active.ring()) {
        const auto center = handles[10];
        const auto distance = std::hypot(e.position.x - center.x, e.position.y - center.y);
        const auto radius = ring_radius(handles);
        if (std::abs(distance - radius) <= best)
            return active.ring_scale || (surface_modifiers(e.modifiers) & keys.transform_ring_mask)
                       ? Handle::RadialScale
                       : Handle::Rotate;
        if (distance > radius)
            return {};
    } else if (!inside(active.box.corners, transform_view().inverse().map({e.position.x, e.position.y})))
        return {};
    return Handle::Translate;
}

bool App::transform_owns_input(const ui::Event& e) const {
    if (!free_transform)
        return false;
    if (free_transform->drag)
        return true;
    if (gesture || helper_drag || dragging || (inspection && inspection->drag))
        return false;
    if (e.button == 2)
        return false;
    const auto mask = contact_modifiers(e.modifiers);
    const auto* rule = modifier_rule(mask);
    if ((!rule || rule->action == Native) && e.device != ui::Device::Eraser)
        return true;
    // A grip owns its gesture. Everywhere else, dispatch the actual profile
    // rule, including tool/layer/subtool overrides and Space combinations.
    const auto hit = transform_target(e);
    if (!hit)
        return false;
    if (*hit != Handle::Translate)
        return true;
    return mask && mask == keys.transform_frame_mask;
}

void App::transform_input(const ui::Event& e, Screen doc) {
    auto& active = *free_transform;
    if (e.type == ui::Input::Cancel) {
        if (active.drag) {
            if (!active.lighting())
                set_transform_box(active.drag->start);
            active.drag.reset();
            if (active.placement && transform_current()) {
                try {
                    publish_placement();
                } catch (const std::exception& error) {
                    cancel_transform();
                    message(tr(error.what()));
                }
            } else if (active.lighting())
                refresh_light();
            if (scene().contains(Canvas))
                scene().invalidate(Canvas);
        }
        return;
    }
    if (active.committing || active.preparing)
        return;
    Point at{doc.x, doc.y};
    if (e.type == ui::Input::Down) {
        if (!transform_current()) {
            cancel_transform();
            return;
        }
        auto hit = transform_target(e);
        if (!hit && active.lighting() && canvas_input.contains(e.position))
            hit = Handle::Translate;
        if (!hit)
            return;
        auto handle = *hit;
        const auto mods = surface_modifiers(e.modifiers);
        // Freeze the operation at contact. Key-up and tip-up can arrive in
        // either order, especially when a tablet switch emulates a modifier.
        const bool frame = active.frame_only || (mods & keys.transform_frame_mask);
        const bool edit = handle < Handle::Rotate && (active.edit_points || (mods & keys.transform_points_mask));
        const bool body = active.lighting() && handle == Handle::Translate && !frame;
        if (body && reference_input().rotate_drag)
            handle = Handle::Rotate;
        const bool edge = active.material_frame && !preferences_.reference_controls.keep_ratio && !frame &&
                          handle >= Handle::Top && handle <= Handle::Left;
        const auto mode = edge ? DragMode::AxisScale
                          : active.lighting() && !(active.material_frame && handle == Handle::Pivot)
                              ? DragMode::LightTable
                          : edit ? DragMode::Points
                                 : DragMode::Scale;
        auto axis = Form::Drag;
        if (handle == Handle::Translate) {
            const auto tool = active.material_frame ? Tool::Move
                              : active.lighting()   ? Tool::LightMove
                                                    : Tool::Transform;
            if (const auto* s = keys.slot(keys.current(options.tool)); s && s->target() == tool)
                axis = s->options.process.input;
        }
        active.drag.emplace(TransformSession::Drag{active.box, handle, at, mode, axis, frame});
        active.drag->click = body;
        scene().invalidate(Canvas);
        return;
    }
    if (!active.drag || (e.type != ui::Input::Move && e.type != ui::Input::Up))
        return;
    auto& drag = *active.drag;
    if (drag.click && !drag.moved) {
        const auto distance = std::hypot(at.x - drag.press.x, at.y - drag.press.y) * paper.w /
                              project.active().document->data.base.width();
        drag.moved = distance >= (e.device == ui::Device::Touch ? 5. : 2.);
        if (!drag.moved) {
            if (e.type == ui::Input::Up) {
                active.drag.reset();
                if (reference_input().click_center)
                    position_reference_center(at);
            }
            return;
        }
    }
    if (active.lighting()) {
        active.fit_choice = 0;
        if (drag.handle == Handle::Pivot || drag.frame_only)
            active.center_choice = 0;
    }
    if (drag.translation == Form::Horizontal)
        at.y = drag.press.y;
    if (drag.translation == Form::Vertical)
        at.x = drag.press.x;
    if (drag.handle == Handle::Translate && !active.lighting()) {
        const auto pitch = movement::pitch(project.active().document->data, active.targets);
        const auto origin = drag.start.corners[0];
        auto align = [pitch](double at, double press, double pos) {
            return at == press ? press : press + movement::snap(pos + at - press, pitch) - pos;
        };
        at = {align(at.x, drag.press.x, origin.x), align(at.y, drag.press.y, origin.y)};
    }
    if (auto next = drag.start.drag(drag.handle, drag.press, at, active.preview.hull, drag.mode, drag.frame_only))
        set_transform_box(*next);
    if (e.type == ui::Input::Up) {
        active.drag.reset();
        if (active.placement) {
            try {
                publish_placement();
            } catch (const std::exception& error) {
                cancel_transform();
                message(tr(error.what()));
            }
        } else if (active.lighting())
            refresh_light();
    }
    scene().invalidate(Canvas);
}

namespace {
ui::Picture light_pixels(const Cached& data, const Reference& ref, const LightOptions& options, int opacity) {
    if (ref.mode == PreviewReferenceMode::Color && options.multiply && !data.background)
        return data.picture;
    const auto w = data.picture->width, h = data.picture->height;
    if (data.pixels.size() != std::size_t(w) * h)
        return {};
    // Bake the reference's color mapping once. During a gesture, the GPU
    // updates just the nine coefficients instead of resampling the full cel.
    ReferenceView view{int(w), int(h), data.pixels};
    view.options.effective_opacity_percent = options.multiply ? 100 : opacity;
    view.options.see_through = options.see_through;
    view.options.mode = ref.mode;
    view.options.monotone_color = Pixel::rgba8(ref.tint >> 16, ref.tint >> 8 & 255, ref.tint & 255);
    view.blend = options.multiply ? ReferenceBlend::Multiply : ReferenceBlend::Native;
    std::vector<PreviewPixel> pixels(data.pixels.size());
    layer_references(pixels, {0, 0, int(w), int(h)}, std::span(&view, 1));
    auto image = std::make_shared<ui::Image>(w, h);
    image->color_space = 1;
    if (options.multiply)
        display_rgba(pixels, image->rgba);
    else
        for (std::size_t i = 0; i < pixels.size(); ++i)
            straight(image->rgba.data() + 4 * i, pixels[i]);
    return image;
}
void cross(ui::Painter& p, Screen at, ui::Color ink, float width) {
    p.line({at.x - 9, at.y}, {at.x + 9, at.y}, ink, width);
    p.line({at.x, at.y - 9}, {at.x, at.y + 9}, ink, width);
}
}  // namespace

void App::paint_applied_transform(ui::Painter& p, ui::Sampling sampling) {
    const auto& applied = *applied_transform;
    auto source = source_area(applied.preview.bounds);
    auto view = transform_view();
    p.projected_image(applied.preview.background, (view * source).m, 1, sampling);
    p.projected_image(applied.preview.source, (view * applied.content * source).m, 1, sampling);
}
void App::paint_transform(ui::Painter& p) {
    if (!transform_current())
        return;
    auto& state = *free_transform;
    const auto view = transform_view();
    const auto projected = view * state.box.content;
    auto& preview = state.preview;
    const auto sample =
        paper.w >= project.active().document->data.base.width() ? ui::Sampling::Nearest : ui::Sampling::Linear;
    selection_damage = {};
    if (state.placement) {
        auto& edit = *state.placement;
        if (((state.drag && !state.drag->frame_only) || state.adjusting || state.two_finger) &&
            state.box.content != edit.applied && prepare_placement_preview(edit)) {
            const auto& page = project.active().document->data.base;
            p.transformed_image(paper, edit.below, paper_transform, {1, 1, 1, 1}, sample);
            paint_placement(p, edit.texture, state.box.content * edit.base, edit.opacity, page.width(), page.height());
            p.transformed_image(paper, edit.above, paper_transform, {1, 1, 1, 1}, sample);
        }
    } else if (state.lighting()) {
        auto clip = p.clipped(paper_transform.bounds(paper));
        auto visible = project.references();
        std::ranges::reverse(visible);
        for (auto row : visible) {
            auto table = preferences_.table;
            table.multiply = row.multiply.value_or(table.multiply);
            if (!state.includes(row))
                continue;
            reference_color(row);
            auto it = cache.find(row.id);
            if (it == cache.end() || !it->second.picture || !project.current(it->second.key))
                continue;
            auto opacity = legacy_rt_mul_div(row.opacity, project.table_opacity(), 100).value();
            auto& slot = state.textures[row.key()];
            if (!slot.prepared || slot.key != it->second.key)
                slot = {it->second.key, light_pixels(it->second, row, table, opacity)};
            if (!slot.prepared)
                continue;
            const double w = slot.prepared->width, h = slot.prepared->height;
            const auto source = Homography::translate(row.flip_x ? w : 0, row.flip_y ? h : 0) *
                                Homography::scale(row.flip_x ? -w : w, row.flip_y ? -h : h);
            // The live numerical pose already includes the current gesture.
            const auto matrix = view * row.matrix() * source;
            clip.projected_image(slot.prepared, matrix.m, table.multiply ? opacity * .01f : 1.f,
                                 table.quality || row.pose != ReferencePose{} || row.warp != Homography{}
                                     ? ui::Sampling::Linear
                                     : ui::Sampling::Nearest,
                                 table.multiply);
        }
    } else if (preview.source) {
        const auto target = source_area(preview.bounds);
        if (state.box.content != Homography{}) {
            p.projected_image(preview.background, (view * target).m, 1, sample);
            p.projected_image(preview.source, (projected * target).m, 1, sample);
        }
        if (show_selection) {
            p.projected_outline(preview.mask, (projected * target).m, float(dash_phase));
            selection_damage = canvas_is_root ? scene().viewport() : canvas_input;
        }
    }
    if (state.committing)
        return;
    const auto controls = transform_handles();
    const auto white = ui::Color::rgb(0xffffff), blue = ui::Color::rgb(0x1686ee), orange = ui::Color::rgb(0xe67919);
    auto line = [&](Screen a, Screen b, ui::Color color) {
        p.line(a, b, ui::Color::rgb(0xffffff, .85f), 3.f);
        p.line(a, b, color, 1.4f);
    };
    auto handle = [&](int i, ui::Color color, float radius, bool filled) {
        if (state.drag && int(state.drag->handle) == i)
            radius += 2;
        const auto at = controls[i];
        p.box({at.x - radius, at.y - radius, 2 * radius, 2 * radius}, filled ? color : white, radius,
              filled ? white : color, filled ? 1.3f : 2.1f);
    };
    const auto mods = surface_modifiers(active_modifiers);
    const bool frame = state.drag ? state.drag->frame_only : state.frame_only || (mods & keys.transform_frame_mask);
    const bool edit = state.drag ? state.drag->mode == DragMode::Points
                                 : !state.lighting() && (state.edit_points || (mods & keys.transform_points_mask));
    for (int i = 0; i < 4; ++i)
        line(controls[i], controls[(i + 1) % 4], frame ? orange : blue);
    if (state.ring()) {
        const auto center = controls[10];
        const auto r = ring_radius(controls);
        const bool scale = state.drag ? state.drag->handle == Handle::RadialScale
                                      : state.ring_scale || (mods & keys.transform_ring_mask);
        const bool grabbed = state.drag && (state.drag->handle == Handle::Rotate || scale);
        auto ring = [&](float width, ui::Color color) {
            const auto radius = r + width * .5f;
            p.box({center.x - radius, center.y - radius, 2 * radius, 2 * radius}, {0, 0, 0, 0}, radius, color, width);
        };
        ring(grabbed ? 4.f : 3.f, ui::Color::rgb(0xffffff, .85f));
        ring(grabbed ? 2.4f : 1.35f, frame ? orange : scale ? ui::Color::rgb(0x008d78) : blue);
    } else {
        line(controls[4], controls[8], blue);
        line(controls[6], controls[9], orange);
        handle(8, blue, 7.5f, false);
        handle(9, orange, 7.5f, false);
    }
    for (int i = 0; i < 8; ++i)
        handle(i, frame ? orange : blue, 5.6f, !edit);
    cross(p, controls[10], white, 3.6f);
    cross(p, controls[10], ui::Color::rgb(0x151719), 1.5f);
}

void App::transform_controls(ui::Rect bounds) {
    const auto& state = *free_transform;
    if (bounds.w < 92 || bounds.h < control_height)
        return;
    const bool light = state.lighting();
    const float w = std::min(light ? 301.f : 406.f, bounds.w - 10);
    const bool compact = w < (light ? 262.f : 360.f);
    const auto x = (bounds.w - w) / 2, y = bounds.h - control_height - 5;
    ui::Widget group{bar, Canvas, ui::Kind::Panel, {x, y, w, control_height}, 2};
    group.radius = 14;
    group.translucent = preferences_.placement != GlassPlacement::Off;
    put(std::move(group));
    const bool ready = !state.committing && !state.preparing;
    if (light && y > 37) {
        auto choices = placement_targets();
        if (state.material_frame)
            std::erase_if(choices,
                          [](const auto& entry) { return entry.first.kind == ReferenceTarget::Kind::LightTable; });
        if (state.placement || choices.size() > 1) {
            const auto selected = state.placement ? state.placement->target : ReferenceTarget{};
            std::size_t index = 0;
            std::vector<std::string> titles;
            for (const auto& [target, label] : choices) {
                if (selected == target)
                    index = titles.size();
                titles.push_back(label);
            }
            if (!titles.empty())
                dropdown(bar + 7, Canvas, {x, 6, w, 30}, std::move(titles), index, [this, choices](std::size_t n) {
                    if (n < choices.size())
                        begin_transform(true, choices[n].first);
                });
        }
    }
    const int parts = light ? 3 : 4;
    const float step = std::min(36.f, (w - 8) / (parts + 1));
    auto reset = [this] {
        if (!free_transform)
            return;
        if (free_transform->lighting()) {
            reset_reference_transform();
            return;
        }
        set_transform_box(free_transform->original);
        free_transform->frame_only = false;
        free_transform->edit_points = false;
        free_transform->ring_scale = false;
        rebuild = true;
    };
    auto frame = [this] {
        if (!free_transform)
            return;
        free_transform->frame_only = !free_transform->frame_only;
        message(keys.hint(free_transform->frame_only       ? "transform.position_help"
                          : free_transform->material_frame ? "placement.help"
                          : free_transform->lighting()     ? "transform.light_help"
                                                           : "transform.help"));
        rebuild = true;
    };
    auto alternate = [this] {
        if (!free_transform)
            return;
        if (free_transform->lighting()) {
            if (free_transform->material_frame)
                preferences_.reference_controls.keep_ratio = !preferences_.reference_controls.keep_ratio;
            else {
                free_transform->ring_scale = !free_transform->ring_scale;
                message(keys.hint(free_transform->ring_scale ? "transform.ring_help" : "transform.light_help"));
            }
        } else {
            free_transform->edit_points = !free_transform->edit_points;
            message(keys.hint(free_transform->edit_points ? "transform.points_help" : "transform.help"));
        }
        rebuild = true;
    };
    const auto mode_id = light ? bar + 6 : bar + 5;
    const auto mode_title = tr(state.material_frame ? "placement.ratio"
                               : light              ? "transform.ring_scale"
                                                    : "transform.points");
    const bool mode_active = state.material_frame ? preferences_.reference_controls.keep_ratio
                             : light              ? state.ring_scale
                                                  : state.edit_points;
    auto leave = [this] { cancel_transform(); };
    auto ok = [this] { accept_transform(); };
    icon(bar + 4, bar, {4, 3, step, 34}, Glyph::Reset, tr("transform.reset"), reset, false, ready);
    if (compact) {
        const auto next = (w - 8 - step) / parts;
        icon(bar + 1, bar, {4 + step, 3, next, 34}, Glyph::Move, tr("transform.frame_only"), frame, state.frame_only,
             ready);
        icon(mode_id, bar, {4 + step + next, 3, next, 34}, light ? Glyph::Zoom : Glyph::Transform, mode_title,
             alternate, mode_active, ready);
        if (light) {
            icon(bar + 2, bar, {4 + step + 2 * next, 3, next, 34}, Glyph::Close, tr("cue.close"), leave);
            return;
        }
        icon(bar + 2, bar, {4 + step + (parts - 2) * next, 3, next, 34}, Glyph::Close, tr("dialogs.cancel"), leave);
        icon(bar + 3, bar, {4 + step + (parts - 1) * next, 3, next, 34}, Glyph::Check, tr("media.apply"), ok, true,
             ready);
    } else {
        const auto width = (w - 8 - step) / parts;
        auto slot = [&](int n) { return ui::Rect{6 + step + n * width, 4, width - 4, 32}; };
        button(bar + 1, bar, slot(0), tr("transform.frame_only"), frame, state.frame_only, ready,
               tr("transform.position_help"));
        button(mode_id, bar, slot(1), mode_title, alternate, mode_active, ready,
               tr(state.material_frame ? "placement.help"
                  : light              ? "transform.ring_help"
                                       : "transform.points_help"));
        if (light) {
            icon(bar + 2, bar, slot(2), Glyph::Close, tr("cue.close"), leave);
            return;
        }
        button(bar + 2, bar, slot(parts - 2), tr("dialogs.cancel"), leave);
        button(bar + 3, bar, slot(parts - 1),
               tr(state.preparing    ? "transform.wait"
                  : state.committing ? "transform.busy"
                                     : "media.apply"),
               ok, true, ready);
    }
}
}  // namespace retas::studio
