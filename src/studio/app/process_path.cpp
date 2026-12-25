#include "app.hpp"
#include "../project/movement.hpp"
#include "eraser_options.hpp"
#include "vector_target.hpp"
#include "retas/layer_move.hpp"
#include "../../document/layer_groups.hpp"
#include "../../tools/layer_actions.hpp"
#include "../../tools/layer_reference.hpp"
#include "../../tools/process_geometry.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace retas::studio {
namespace {
ToolPath points_of(const std::vector<ui::Point>& values, const std::vector<double>& pressure) {
    ToolPath result;
    result.reserve(values.size());
    for (std::size_t i = 0; i < values.size(); ++i) {
        auto q = values[i];
        ToolPoint p{q.x, q.y, i < pressure.size() ? pressure[i] : 1.};
        if (result.empty() || p.x != result.back().x || p.y != result.back().y)
            result.push_back(p);
        else
            result.back().pressure = std::max(result.back().pressure, p.pressure);
    }
    return result;
}
bool radial_guide(const ProcessSettings& cfg) {
    return cfg.input == Form::Line && (cfg.output == Output::GuideOval || cfg.output == Output::Concentric);
}
ToolPath compass(ToolPoint a, ToolPoint b) {
    const double radius = std::hypot(b.x - a.x, b.y - a.y);
    return {{a.x - radius, a.y - radius}, {a.x + radius, a.y + radius}};
}
}  // namespace
std::optional<std::pair<std::size_t, std::size_t>> hit_art(const DocumentData& data, ToolPoint p,
                                                           const ProcessSettings* cfg) {
    auto x = int(std::floor(p.x)), y = int(std::floor(p.y));
    if (x < 0 || y < 0 || x >= data.base.width() || y >= data.base.height())
        return {};
    for (std::size_t i = data.layers.size(); i-- > 0;) {
        const auto& l = data.layers[i];
        if (l.opaque || !l.common.flags[1] || !l.common.opacity || !l.appearance.visible() ||
            (cfg && excluded_reference(l, *cfg)))
            continue;
        const bool object_mode = cfg && cfg->output == Output::EditObject;
        if (object_mode && !(cfg->parameters.blank_gestures & objects::switch_layer) &&
            i != std::size_t(data.current_layer))
            continue;
        const auto dx = std::int64_t(x) - l.common.x, dy = std::int64_t(y) - l.common.y;
        if (dx < 0 || dy < 0 || dx >= l.common.width || dy >= l.common.height)
            continue;
        const int lx = int(dx), ly = int(dy);
        if (!l.appearance.coverage(lx, ly))
            continue;
        for (std::size_t j = l.planes.size(); j-- > 0;) {
            const auto& plane = l.planes[j];
            if (plane.opaque || !plane.common.flags[1] || !plane.common.opacity ||
                (cfg && excluded_reference(plane, *cfg)))
                continue;
            if (object_mode && !selectable_object(l, plane, cfg->parameters))
                continue;
            if (plane.raster && plane.raster->can_edit() && plane.raster->resolution == l.common.resolution) {
                if (plane.raster->pixel(lx, ly).a)
                    return {{i, j}};
                continue;
            }
            // Keep the complete owner graph and its ordering. Suppressing
            // siblings never renumbers native vertex or stroke references.
            DocumentData view;
            view.base = data.base;
            view.dga = data.dga;
            view.current_layer = 0;
            view.layers.push_back(l);
            auto& item = view.layers.front();
            item.current_plane = int(j);
            for (std::size_t n = 0; n < l.planes.size(); ++n)
                if (n != j)
                    item.planes[n].common.flags[1] = 0;
            if (PreviewScene(view).render_layers({x, y, 1, 1}).pixel(x, y).a)
                return {{i, j}};
        }
    }
    return {};
}

namespace {
std::vector<std::size_t> moving_layers(const DocumentData& d, const ArtChecks& checks) {
    auto targets = checks.empty() ? selected_move_layers(d) : std::vector<std::size_t>{};
    if (!checks.empty())
        for (const auto& [index, planes] : selected_art(d, checks, ArtUse::Clipboard))
            targets.push_back(index);
    if (targets.empty() && checks.empty() && d.current_layer >= 0)
        targets.push_back(std::size_t(d.current_layer));
    std::erase_if(targets, [&](auto i) {
        const auto& l = d.layers.at(i);
        return !layer_move_eligible(l) || l.appearance.group_locked || !l.appearance.visible();
    });
    return targets;
}
}  // namespace
unsigned App::move_pitch(ui::Point start, bool from_selection) const {
    auto& doc = *project.active().document;
    if (from_selection)
        return movement::pitch(doc.data, selected_art(doc.data, checked_art(), ArtUse::Transform));
    if (view_config.parameters.move_inside && doc.region_selection.active()) {
        ArtChecks all;
        for (const auto& l : doc.data.layers)
            if (layer_move_eligible(l) && l.appearance.visible())
                all.layers.insert(l.common.runtime_identity);
        return movement::pitch(doc.data, selected_art(doc.data, all, ArtUse::Transform));
    }
    if (view_config.view.pick_under_pointer) {
        auto clicked = hit_art(doc.data, {start.x, start.y});
        return clicked ? movement::pitch(doc.data, std::array{clicked->first}) : 1;
    }
    return movement::pitch(doc.data, moving_layers(doc.data, checked_art()));
}
void App::move_art(ui::Point start, ui::Point end, bool from_selection) {
    if (!project.active_id() || !project.editable())
        return;
    const auto pitch = move_pitch(start, from_selection);
    const double dx = movement::snap(end.x - start.x, pitch), dy = movement::snap(end.y - start.y, pitch);
    if (!(dx >= INT_MIN && dx <= INT_MAX && dy >= INT_MIN && dy <= INT_MAX))
        throw std::invalid_argument("transform.invalid");
    auto& doc = *project.active().document;
    const auto& cfg = view_config.parameters;
    const bool through = !from_selection && cfg.move_inside && doc.region_selection.active();
    const bool copy = !from_selection && cfg.keep_original;
    const bool pick = !from_selection && view_config.view.pick_under_pointer && !through;
    std::optional<std::pair<std::size_t, std::size_t>> clicked;
    if (pick) {
        clicked = hit_art(doc.data, {start.x, start.y});
        if (!clicked)
            return;
        auto& l = doc.data.layers.at(clicked->first);
        if (!layer_move_eligible(l) || l.planes.at(clicked->second).common.flags[0])
            return;
    }
    auto select = [&](const std::vector<std::size_t>& targets) {
        if (from_selection || !cfg.select_moved || targets.empty())
            return;
        auto top = targets.back();
        project.select_plane(top, clicked ? clicked->second : std::size_t(doc.data.layers.at(top).current_plane));
        for (auto& l : doc.data.layers)
            l.common.flags[2] = 0;
        for (auto i : targets)
            doc.data.layers.at(i).common.flags[2] = 1;
        auto& checks = art_checks[project.active_id()];
        checks = {};
        if (targets.size() > 1)
            for (auto i : targets)
                checks.layers.insert(doc.data.layers.at(i).common.runtime_identity);
        rebuild = true;
    };
    if (through || from_selection) {
        if (!dx && !dy)
            return;
        auto area = doc.region_selection;
        if (doc.data.dga)
            area.vector_flags = preferences_.line_selection;
        ArtChecks checks;
        if (through) {
            for (auto& l : doc.data.layers)
                if (layer_move_eligible(l) && l.appearance.visible())
                    checks.layers.insert(l.common.runtime_identity);
        } else
            checks = checked_art();
        auto targets = selected_art(doc.data, checks, ArtUse::Transform);
        if (targets.empty())
            return;
        auto result = transform_checked_art(doc.data, area, doc.region_selection, Homography::translate(dx, dy),
                                            targets, false, {}, copy);
        if (!result.changed)
            return;
        std::vector<std::size_t> changed;
        if (!from_selection && cfg.select_moved) {
            for (auto& [i, planes] : targets) {
                const auto& prior = doc.data.layers[i];
                const auto& after = result.data.layers[i];
                if (prior.specific != after.specific || std::ranges::any_of(planes, [&](auto j) {
                        const auto& p = prior.planes[j];
                        return p.raster && !p.raster->same_pixels(*after.planes[j].raster);
                    }))
                    changed.push_back(i);
            }
        }
        publish_transform(doc, std::move(result), tr("drawing_tools.move_layer"));
        select(changed);
        return;
    }
    auto targets = clicked ? std::vector<std::size_t>{clicked->first} : moving_layers(doc.data, checked_art());
    if (targets.empty())
        return;
    if (!dx && !dy) {
        select(targets);
        return;
    }
    if (copy) {
        Document staged(doc.data);
        staged.set_history_limit(1);
        std::set<std::uint64_t> copies;
        for (auto i = targets.rbegin(); i != targets.rend(); ++i) {
            const auto parent = staged.data.layers.at(*i).appearance.group;
            folders::Tree tree(staged.data);
            const auto& list = tree.at(parent).children;
            auto at = std::ranges::find(list, folders::Item{0, *i});
            if (at == list.end())
                throw std::invalid_argument("layers.invalid_appearance");
            move_layer_entry(staged, 0, *i, parent, std::size_t(at - list.begin()) + 1, true);
            copies.insert(staged.data.layers.at(staged.data.current_layer).common.runtime_identity);
        }
        targets.clear();
        for (std::size_t n = 0; n < staged.data.layers.size(); ++n) {
            auto& layer = staged.data.layers[n];
            if (copies.contains(layer.common.runtime_identity))
                targets.push_back(n);
            if (!cfg.select_moved) {
                auto it = std::ranges::find_if(doc.data.layers, [&](auto& prior) {
                    return prior.common.runtime_identity == layer.common.runtime_identity;
                });
                layer.common.flags[2] = it != doc.data.layers.end() && it->common.flags[2];
                if (it == doc.data.layers.begin() + doc.data.current_layer)
                    staged.data.current_layer = int(n);
            }
        }
        if (!movement::move_layers(staged, targets, dx, dy))
            return;
        doc.transact(tr("drawing_tools.move_layer"), [&](auto& d) { d = std::move(staged.data); });
    } else {
        auto staged = doc;
        auto before = staged.data;
        auto attached = staged.attached_temporary_layers();
        if (!movement::move_layers(staged, targets, dx, dy))
            return;
        staged.commit_layer_move(std::move(before), std::move(attached), tr("drawing_tools.move_layer"));
        std::swap(doc, staged);
    }
    select(targets);
}
bool App::shape_input(Tool t) const {
    if (!follows_trace(t))
        return false;
    const auto* source = keys.slot(contact_subtool.empty() ? keys.current(t) : contact_subtool);
    return source && source->target() == t && source->options.process.input != Form::Brush;
}
void App::process_trace(ToolPath path, Tool t, const ProcessSettings& cfg) {
    if (path.empty())
        return;
    auto brush = options;
    keys.contact(contact_subtool, brush, t);
    brush.tablet = helper_device == ui::Device::Pen || helper_device == ui::Device::Eraser;
    brush.touch = helper_device == ui::Device::Touch;
    if (brush.tablet && (t == Tool::Ink || t == Tool::Mix))
        brush.pressure_response = std::make_shared<const brush::PressureCurve>(
            preferences_.response(contact_tablet.vendor, false, contact_tablet.product));
    brush.process = cfg;
    brush.paint_mask = painting_mask(t);
    brush.mask_effect = brush.paint_mask ? mask_effect : fx::Target{};
    brush.tool = t;
    brush.view_scale = paper.w / project.active().document->data.base.width();
    brush.secondary_color = pack_ink(ink_colors[1 - ink_index]);
    if ((t == Tool::Ink && brush.ink_style && brush.ink_style->snap) || t == Tool::Pen || t == Tool::Brush ||
        t == Tool::Pencil || t == Tool::Dot || t == Tool::Eraser) {
        if (auto it = guides.find(project.active_id());
            it != guides.end() && it->second.enabled && ruler_visible(it->second)) {
            if (it->second.kind == Output::Symmetry)
                brush.guide = std::make_shared<const SnapGuide>(it->second);
            else {
                const auto start = path.front();
                for (auto& q : path)
                    q = it->second.project(q, start);
            }
        }
    }
    if (t == Tool::Clone) {
        const auto id = project.active_id();
        if (!clone_origins.contains(id)) {
            clone_origins[id] = path.front();
            clone_anchors.erase(id);
            message(tr("studioTools.stampReady"));
            rebuild = true;
            return;
        }
        auto pos = clone_origins.at(id);
        if (cfg.output == Output::Clone) {
            auto anchor = clone_anchors.try_emplace(id, path.front()).first->second;
            pos.x += path.front().x - anchor.x;
            pos.y += path.front().y - anchor.y;
        }
        brush.process.src_x = pos.x;
        brush.process.src_y = pos.y;
    }
    if (t == Tool::Mix)
        if (auto* slot = keys.slot(contact_subtool))
            brush.ink_title = slot->title;
    if (t == Tool::Pen || t == Tool::Brush || t == Tool::Ink || t == Tool::Pencil) {
        auto* binding = keys.slot(contact_subtool);
        double opacity = binding && !binding->route.empty() ? cfg.opacity * .01 : ink_opacity;
        brush.color = (brush.color & 0x0000ffffffffffffULL) | (std::uint64_t(std::round(opacity * 65535)) << 48);
    }
    if (t == Tool::Pen) {
        brush.pen.sampling = false;
        brush.pen.magnet = false;
    }
    apply_eraser_tip(keys, brush);
    auto sample = [](ToolPoint p) { return VectorBrushStrokeSample{{p.x, p.y}, p.pressure}; };
    auto label = t == Tool::Ink ? brush.ink_title : tool_name(t);
    auto pose = [&](std::size_t i) { return path_pose(helper_axes, cfg.input, i, path.size()); };
    auto job = strokes.begin(project, brush, sample(path.front()), pose(0), label, window->waker());
    for (std::size_t n = 1; n + 1 < path.size(); ++n)
        job->feed(sample(path[n]), pose(n));
    job->end(sample(path.back()), pose(path.size() - 1));
    submitted_packets = std::max<std::size_t>(2, path.size());
    computed_packets = 0;
    stamp_tiles = fixed_spans = moving_spans = 0;
    stamp_ms = inbox_ms = 0;
    gesture = std::move(job);
}

bool App::process_helper(Document& doc, Tool tool) {
    ToolPath points;
    if (point_path) {
        // Cubic controls can coincide with their endpoints. Removing such a
        // duplicate changes the specified curve into a different gesture.
        for (std::size_t i = 0; i < helper.size(); ++i)
            points.push_back({helper[i].x, helper[i].y, helper_pressure[i]});
    } else
        points = points_of(helper, helper_pressure);
    if (points.empty())
        return false;
    const auto settings = process_for(tool);
    const auto zoom = paper.w / doc.data.base.width();
    const bool tablet = helper_device == ui::Device::Pen || helper_device == ui::Device::Eraser;
    if (!follows_trace(tool) || settings.parameters.snap_to_frame)
        points = prepare_path(points, settings, doc.data.base, tablet, zoom);
    if (points.empty())
        return false;
    if (follows_trace(tool)) {
        auto paths = construct_paths(points, settings);
        if (paths.empty() || paths.front().empty())
            return false;
        process_trace(std::move(paths.front()), tool, settings);
        return bool(gesture);
    }
    if (tool == Tool::Ruler) {
        auto id = project.active_id();
        if (points.size() == 1 && settings.output == Output::Perspective)
            points.push_back(points.front());
        if (points.size() < 2)
            return false;
        auto owner = doc.data.layers.at(doc.data.current_layer).common.runtime_identity;
        auto found = guides.find(id);
        auto ruler = create_ruler(points, settings, owner, found == guides.end() ? nullptr : &found->second);
        if (ruler.points.size() < 2)
            guides.erase(id);
        else
            guides[id] = std::move(ruler);
        guide_start.reset();
        rebuild = true;
        return false;
    }
    if (settings.output == Output::PickPlane) {
        pick_planes(points, settings);
        return false;
    }
    if (tool == Tool::LayerPick) {
        if (settings.input == Form::Box || settings.input == Form::Ellipse) {
            pick_area(points.front(), points.back(), settings.input);
            return false;
        }
        if (auto hit = hit_art(doc.data, points.back(), &settings)) {
            project.select_plane(hit->first, hit->second);
            message(plane_title(hit->first, hit->second));
            resolve_tool();
        }
        return false;
    }
    auto edit = options;
    edit.tool = tool;
    edit.process = settings;
    edit.paint_mask = painting_mask(tool);
    edit.mask_effect = edit.paint_mask ? mask_effect : fx::Target{};
    edit.view_scale = zoom;
    edit.tablet = tablet;
    if (auto it = guides.find(project.active_id());
        it != guides.end() && it->second.enabled && ruler_visible(it->second)) {
        if (tool == Tool::Effects && settings.output == Output::Focus && settings.parameters.radial_ruler &&
            it->second.kind == Output::Vanishing && !it->second.points.empty() && settings.input == Form::Ellipse) {
            const auto center = it->second.points.front();
            if (!settings.parameters.center) {
                auto a = points.front(), b = points.back();
                points.back() = {center.x + (b.x - a.x) * .5, center.y + (b.y - a.y) * .5};
                edit.process.parameters.center = true;
            }
            points.front() = center;
        } else if (tool == Tool::Redraw && settings.parameters.redraw_snap && it->second.kind != Output::Symmetry) {
            const auto begin = points.front();
            for (auto& point : points)
                point = it->second.project(point, begin);
        } else if (settings.input == Form::Flood && settings.snap_symmetry && it->second.kind == Output::Symmetry)
            edit.guide = std::make_shared<const SnapGuide>(it->second);
        else if (settings.shape_snap && (fixed_input(settings.input) || settings.input == Form::Line ||
                                         settings.input == Form::Polyline || curve_input(settings.input))) {
            if (it->second.kind == Output::Symmetry)
                edit.guide = std::make_shared<const SnapGuide>(it->second);
            else {
                const auto start = points.front();
                for (auto& pt : points) {
                    auto snap = it->second.project(pt, start);
                    if (!fixed_input(settings.input) || std::hypot(pt.x - snap.x, pt.y - snap.y) * zoom <= 6.)
                        pt = snap;
                }
            }
        }
    }
    if ((tool == Tool::FillRegion || tool == Tool::SelectRegion) && settings.all_layers &&
        settings.source == FillSource::Selected) {
        // Take the same snapshot of visible checks as transform and liquify.
        // The filter itself decides whether a locked source can contribute.
        edit.targets = std::make_shared<const ArtTargets>(
            checked_art().empty() ? ArtTargets{} : selected_art(doc.data, checked_art(), ArtUse::Clipboard));
    }
    if (transparent_ink)
        edit.color = 0x0000ffffffffffffull;
    edit.secondary_color = pack_ink(ink_colors[1 - ink_index]);
    edit.range_bounds = {int(std::floor(points.front().x)), int(std::floor(points.front().y)), 1, 1};
    if (tool == Tool::Redraw && settings.input != Form::Brush)
        points = construct_paths(points, settings).front();
    edit.input_path = std::make_shared<const ToolPath>(std::move(points));
    queue_filter(std::move(edit), tool_name(tool));
    return true;
}

bool App::ruler_visible(const SnapGuide& guide) const {
    if (!project.active_id() || project.blank())
        return false;
    auto& d = project.active().document->data;
    return d.current_layer >= 0 && std::size_t(d.current_layer) < d.layers.size() &&
           guide.visible_on(d.layers.at(d.current_layer).common.runtime_identity);
}
void App::snap_packet(VectorBrushStrokeSample& s, bool down) const {
    auto it = guides.find(project.active_id());
    if (it == guides.end() || !it->second.enabled || !ruler_visible(it->second))
        return;
    ToolPoint p{s.client.x, s.client.y, s.pressure};
    auto q = it->second.project(p, down ? p : guide_start.value_or(p));
    s.client = {q.x, q.y};
}

void App::paint_guide(ui::Painter& p) {
    if (motion || !project.active_id() || project.blank() || paper.empty())
        return;
    const auto& page = project.active().document->data.base;
    const auto zoom = paper.w / page.width();
    auto screen = [&](ToolPoint q) {
        return paper_transform.map({paper.x + float(q.x) * zoom, paper.y + float(q.y) * zoom});
    };
    auto cross = [&](ToolPoint q, ui::Color c) {
        auto v = screen(q);
        p.line({v.x - 7, v.y}, {v.x + 7, v.y}, c, 1.5f);
        p.line({v.x, v.y - 7}, {v.x, v.y + 7}, c, 1.5f);
    };
    auto outline = [&](std::span<const ToolPoint> path, ui::Color c, float width) {
        for (std::size_t i = 1; i < path.size(); ++i)
            p.line(screen(path[i - 1]), screen(path[i]), c, width);
    };
    if (auto it = guides.find(project.active_id());
        it != guides.end() && it->second.points.size() >= 2 && ruler_visible(it->second)) {
        auto& ruler = it->second;
        const auto c = ui::Color::rgb(0x9357ea, ruler.enabled ? .8f : .32f);
        const auto a = ruler.points.front(), b = ruler.points.back();
        if (ruler.kind == Output::GuideOval || ruler.kind == Output::Concentric || ruler.kind == Output::GuidePath ||
            ruler.kind == Output::GuideCurve || curved_ruler(ruler.kind))
            outline(ruler_path(ruler), c, 1.35f);
        else if (ruler.kind == Output::Perspective && (!ruler.perspective.empty() || ruler.pending)) {
            if (ruler.pending)
                outline(*ruler.pending, c, 1.2f);
            for (const auto& vanishing : ruler.perspective) {
                cross(vanishing.position, vanishing.locked ? ui::Color::rgb(0xe58433) : c);
                for (auto at : vanishing.handles) {
                    auto d = std::hypot(vanishing.position.x - at.x, vanishing.position.y - at.y);
                    if (d < 1.e-6)
                        continue;
                    auto t = std::hypot(page.width(), page.height()) * 2 / d;
                    auto dx = (vanishing.position.x - at.x) * t, dy = (vanishing.position.y - at.y) * t;
                    p.line(screen({at.x - dx, at.y - dy}), screen({at.x + dx, at.y + dy}), c, 1.2f);
                }
            }
        } else {
            const auto angle = std::atan2(b.y - a.y, b.x - a.x);
            const double len = std::hypot(page.width(), page.height()) * 2;
            auto axis = [&](double angle) {
                double dx = len * std::cos(angle), dy = len * std::sin(angle);
                p.line(screen({a.x - dx, a.y - dy}), screen({a.x + dx, a.y + dy}), c, 1.3f);
            };
            axis(angle);
            if (ruler.kind == Output::Symmetry)
                for (unsigned i = 1; i < ruler.divisions; ++i)
                    axis(angle + std::numbers::pi * i / ruler.divisions);
        }
        if (ruler.ticks)
            for (const auto& tick : ruler.graduations(page.dpi, zoom))
                p.line(screen(tick[0]), screen(tick[1]), c, 1.2f);
        cross(a, c);
        cross(b, c);
    }
    if (keys.target(options.tool) == Tool::Clone)
        if (auto at = clone_origins.find(project.active_id()); at != clone_origins.end())
            cross(at->second, ui::Color::rgb(0xf36924));
    if ((effective_tool < Tool::Mix && !shape_input(effective_tool)) || helper.empty())
        return;
    auto cfg = process_for(effective_tool);
    const bool brush = cfg.input == Form::Brush;
    auto path = prepare_path(points_of(helper, helper_pressure), cfg, page,
                             helper_device == ui::Device::Pen || helper_device == ui::Device::Eraser, zoom);
    if (path.empty())
        return;
    auto c = ui::Color::rgb(effective_tool == Tool::Ruler ? 0x9357ea : 0x3478d9, .82f);
    if (brush && (effective_tool == Tool::SelectRegion || effective_tool == Tool::FillRegion ||
                  effective_tool == Tool::Redraw)) {
        outline(path, ui::Color::rgb(0x3478d9, .22f), std::max(1.f, cfg.diameter * zoom));
        c.a = .65f;
    }
    if (radial_guide(cfg)) {
        auto ring = cfg;
        ring.input = Form::Ellipse;
        for (const auto& edge : construct_paths(compass(path.front(), path.back()), ring))
            outline(edge, c, 1.3f);
    }
    for (const auto& curve : construct_paths(path, cfg, 16384, inner_frame(page)))
        outline(curve, c, 1.3f);
    if (cfg.input == Form::Line || curve_input(cfg.input)) {
        cross(path.front(), c);
        cross(path.back(), c);
    }
}
}  // namespace retas::studio
