#include "../../tools/vector/drawing_index.hpp"
#include "../../tools/process_geometry.hpp"
#include "app.hpp"
#include "../project/movement.hpp"
#include "retas/clipboard.hpp"
#include "../../document/selection/clipboard_stack.hpp"
#include "retas/light_table.hpp"
#include "../media/image.hpp"
#include "retas/vector_clear_menu.hpp"
#include "retas/clear_menu.hpp"
#include "retas/layer_move.hpp"
#include "retas/mask_geometry.hpp"
#include "retas/shape_tool.hpp"
#include "retas/guide_tool.hpp"
#include "retas/selection_trace_stroke.hpp"
#include "retas/operations.hpp"
#include "retas/filters.hpp"
#include "retas/selection_tools.hpp"
#include "../../vector/geometry/vector_temporary_coordinates.hpp"
#include <cstdio>
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>

namespace retas::studio {
namespace {
using P = ui::Point;
constexpr auto blue = ui::Color::rgb(0x3978e8);
int checked(double x) {
    if (!std::isfinite(x) || x < INT32_MIN || x > INT32_MAX)
        throw std::invalid_argument(tr("drawing_tools.coordinates_outside_the_native_range"));
    return int(x);
}
void check(const auto& result) {
    if (!result.error.empty())
        throw std::runtime_error(result.error);
    if (!result.handled || result.cancelled)
        throw std::runtime_error(tr("drawing_tools.operation_unavailable_on_this_plane"));
}
void select_if_unmarked(DocumentData& data) {
    auto plane = data.active_plane();
    if (!plane)
        return;
    auto& owner = data.layers.at(data.current_layer);
    if (!owner.common.flags[2]) {
        for (auto& layer : data.layers)
            layer.common.flags[2] = 0;
        owner.common.flags[2] = 1;
    }
    if (std::ranges::none_of(owner.planes, [](const auto& p) { return p.common.flags[2] != 0; }))
        plane->common.flags[2] = 1;
}
void select(App& app, std::span<const P> pts, Tool tool, const drawing_edit::Index* spatial) {
    auto& doc = *app.project.active().document;
    const auto width = doc.data.base.width(), height = doc.data.base.height();
    auto start = pts.front(), end = pts.back();
    const auto mode =
        SelectionCombine(app.keys.selection_mode(tool, app.keys.wand.create_type, app.selection_contact_action));
    if (tool == Tool::Rectangle && mode == SelectionCombine::Replace) {
        const auto l = std::clamp(checked(std::floor(std::min(start.x, end.x))), 0, width);
        const auto t = std::clamp(checked(std::floor(std::min(start.y, end.y))), 0, height);
        auto r = std::clamp(checked(std::ceil(std::max(start.x, end.x))), 0, width);
        auto b = std::clamp(checked(std::ceil(std::max(start.y, end.y))), 0, height);
        if (r <= l || b <= t)
            app.select_region(cleared_selection(), tr("drawing_tools.deselect"));
        else
            app.select_region(rectangle_selection({l, t, r - l, b - t}, {}, {width, height}),
                              tr("drawing_tools.rectangular_selection"));
        return;
    }
    auto area = selection_carrier_size(doc.region_selection, width, height);
    auto origin = doc.region_selection.origin;
    BinaryMask mask(area[0], area[1]);
    if (tool == Tool::SelectLine) {
        const auto& layer = doc.data.layers.at(doc.data.current_layer);
        const VectorPoint pos{16 * (double(start.x) - layer.common.x), 16 * (double(start.y) - layer.common.y)};
        auto strokes = spatial ? spatial->nearest(doc, pos, layer.current_plane)
                               : brush::drawing_strokes(layer, std::size_t(layer.current_plane));
        auto hit = brush::nearest_span(strokes, pos);
        if (!hit)
            return;
        const auto& stroke = strokes.at(hit->stroke);
        auto radius = std::max(1.f, std::bit_cast<float>(stroke.half_width_bits) / 16);
        auto& first = stroke.spans.front();
        auto owner = [&](double x, double y) {
            return ContinuousViewPoint{x / 16 + layer.common.x - origin[0], y / 16 + layer.common.y - origin[1]};
        };
        StylosRangeBrush brush(owner(first.x0, first.y0), 1, radius, false, desktop_input_platform);
        for (const auto& seg : stroke.spans) {
            const auto n =
                seg.linear
                    ? 1
                    : std::max(1, int(std::ceil(std::hypot(double(seg.x1) - seg.x0, double(seg.y1) - seg.y0) / 16)));
            for (int i = 1; i <= n; ++i) {
                auto p = retas::brush::point_on_span(seg, double(i) / n);
                brush.append(mask, owner(p.x, p.y), 1, i == n && &seg == &stroke.spans.back());
            }
        }
    } else {
        auto x = [&](float v) { return std::clamp(checked(double(v) - origin[0]), 0, area[0]); };
        auto y = [&](float v) { return std::clamp(checked(double(v) - origin[1]), 0, area[1]); };
        const auto left = x(std::floor(std::min(start.x, end.x))), top = y(std::floor(std::min(start.y, end.y)));
        const auto right = x(std::ceil(std::max(start.x, end.x))), bottom = y(std::ceil(std::max(start.y, end.y)));
        for (int v = top; v < bottom; ++v)
            for (int u = left; u < right; ++u)
                mask.set(u, v);
    }
    auto bounds = mask.extent({0, 0, area[0], area[1]});
    if (bounds.width > 0 && bounds.height > 0)
        app.select_region(combine_selection_mask(doc.region_selection, mode, width, height, bounds, mask),
                          tool == Tool::Rectangle ? tr("drawing_tools.rectangular_selection")
                                                  : tr("drawing_tools.select_stroke_area"));
}
ui::Picture coverage(Rect area, const auto& active) {
    if (area.width <= 0 || area.height <= 0)
        return {};
    auto image = std::make_shared<ui::Image>(area.width, area.height);
    for (int y = 0; y < area.height; ++y) {
        auto* row = image->rgba.data() + std::size_t(y) * area.width * 4;
        for (int x = 0; x < area.width; ++x) {
            row[0] = row[1] = row[2] = 255;
            row[3] = active(area.x + x, area.y + y) ? 255 : 0;
            row += 4;
        }
    }
    return image;
}
}  // namespace
struct App::RangeStroke {
    StrokeOptions options;
    std::shared_ptr<BinaryMask> mask;
    std::optional<StylosRangeBrush> brush;
    std::optional<TraceStrokeSession> trace;
    P origin{};
    const BinaryMask& coverage_mask() const { return trace ? trace->mask() : *mask; }
    struct Block {
        Rect area{};
        ui::Picture image;
    };
    std::map<TileCoord, Block> blocks;
    explicit RangeStroke(Document& doc, const StrokeOptions& settings, Tool tool, const InputProfile& keys,
                         ContinuousViewPoint first, double pressure, float scale)
        : options(settings) {
        const auto& layer = doc.data.layers.at(doc.data.current_layer);
        origin = {float(layer.common.x), float(layer.common.y)};
        if (tool == Tool::Trace) {
            const auto& carrier = doc.region_selection;
            const auto size = selection_carrier_size(carrier, doc.data.base.width(), doc.data.base.height());
            origin = {float(carrier.origin[0]), float(carrier.origin[1])};
            const double dpi = selection_carrier_dpi(carrier, doc.data.base.dpi);
            trace.emplace(size[0], size[1],
                          configure_trace_stroke(keys.trace, dpi, settings.physical_width,
                                                 std::max(1, checked(std::round(4096 * scale)))));
            auto result = trace->begin({std::trunc(first.x), std::trunc(first.y)}, pressure);
            check(result);
            damage(result.dirty);
        } else {
            if (tool == Tool::Dust)
                mask = std::make_shared<BinaryMask>(layer.common.width, layer.common.height);
            else
                mask = make_mask(doc);
            brush.emplace(begin(doc, settings, tool, keys, first, pressure, scale));
        }
        options.tool = tool;
    }
    static std::shared_ptr<BinaryMask> make_mask(Document& doc) {
        auto target = vector_temporary_detail::common(doc, doc.data.layers.at(doc.data.current_layer).common);
        return std::make_shared<BinaryMask>(target.width, target.height);
    }
    static StylosRangeBrush begin(Document& doc, const StrokeOptions& options, Tool tool, const InputProfile& keys,
                                  ContinuousViewPoint first, double pressure, float scale) {
        const auto& smooth = options.smooth;
        FilterToolRangeSettings settings =
            tool == Tool::Dust    ? keys.dust.range
            : tool == Tool::Join  ? options.joint.range
            : tool == Tool::Width ? options.width.range
                                  : FilterToolRangeSettings{smooth.pen_type, smooth.pen_width_mm, smooth.pen_width_px,
                                                            smooth.pressure_on, smooth.sync_view_scale};
        return {first,
                pressure,
                settings,
                options.physical_width,
                doc.data.layers.at(doc.data.current_layer).common.resolution,
                settings.sync_view_scale ? std::max(1, checked(std::round(4096 * scale))) : 4096,
                options.pen.input_platform};
    }
    void append(ContinuousViewPoint p, double force, bool end) {
        if (trace) {
            Point pos{std::trunc(p.x), std::trunc(p.y)};
            auto result = end ? trace->finish(pos, force) : trace->append(pos, force);
            check(result);
            damage(result.dirty);
        } else
            damage(brush->append(*mask, p, force, end));
    }
    void damage(Rect r) {
        if (r.width <= 0 || r.height <= 0)
            return;
        const auto x1 = r.x + r.width, y1 = r.y + r.height;
        for (int y = r.y / 256; y <= (y1 - 1) / 256; ++y)
            for (int x = r.x / 256; x <= (x1 - 1) / 256; ++x) {
                auto& block = blocks[{x, y}];
                auto left = std::max(r.x, x * 256), top = std::max(r.y, y * 256);
                auto right = std::min(x1, x * 256 + 256), bottom = std::min(y1, y * 256 + 256);
                if (block.area.width) {
                    left = std::min(left, block.area.x);
                    top = std::min(top, block.area.y);
                    right = std::max(right, block.area.x + block.area.width);
                    bottom = std::max(bottom, block.area.y + block.area.height);
                }
                block.area = {left, top, right - left, bottom - top};
                block.image.reset();
            }
    }
};
bool App::copy_join_brush(StrokeOptions& edit) const {
    if (!range_stroke || !range_stroke->mask || !range_stroke->brush || helper.empty())
        return false;
    auto mask = std::make_shared<BinaryMask>(*range_stroke->mask);
    // Resolve the last partial stamp exactly as release would, without
    // consuming the active brush or changing its visible coverage.
    auto brush = *range_stroke->brush;
    const auto at = helper.back(), origin = range_stroke->origin;
    brush.append(*mask, {at.x - origin.x, at.y - origin.y}, helper_pressure.back(), true);
    edit.range_bounds = mask->extent({0, 0, mask->width(), mask->height()});
    edit.range = std::move(mask);
    return edit.range_bounds.width && edit.range_bounds.height;
}
void App::select_region(RegionSelection next, const std::string& label) {
    const auto before = project.key(project.active_id());
    if (strokes.select_region(project, std::move(next), label) != Document::SelectionEffect::MaskOnly)
        return;
    const auto after = project.key(before.id);
    // Selection outlines are painted as an overlay. An older render may still
    // be pending: promote only complete previews or patches for this exact edit.
    if (frames)
        frames->observe(after);
    if (auto it = cache.find(before.id); it != cache.end()) {
        auto& entry = it->second;
        if (entry.key == before && entry.picture && entry.error.empty())
            entry.key = after;
        if (entry.updated_key == before)
            entry.updated_key = after;
    }
}
void App::queue_filter(StrokeOptions edit, std::string label) {
    const VectorBrushStrokeSample seed{{double(edit.range_bounds.x), double(edit.range_bounds.y)}, 1};
    submitted_packets = 2;
    computed_packets = 0;
    stamp_tiles = fixed_spans = moving_spans = 0;
    stamp_ms = inbox_ms = 0;
    auto job = strokes.begin(project, edit, seed, {}, std::move(label), window->waker());
    job->end(seed, {});
    gesture = std::move(job);
}
void App::cancel_helpers() {
    if (!gesture && std::exchange(contact_save, ContactSave::None) != ContactSave::None)
        message(tr("save.cancelledStroke"));
    point_release.reset();
    cancel_object_edit();
    drag_selection = false;
    point_path.reset();
    arc_edit.reset();
    if (helper_drag)
        lettering_edit.reset();
    discard_tone();
    correction.reset();
    end_join();
    mask_preview.reset();
    guide_hit.reset();
    range_stroke.reset();
    helper.clear();
    helper_pressure.clear();
    helper_axes.clear();
    helper_owner.reset();
    helper_drag = false;
    if (moving_reference) {
        for (const auto& ref : drag_references)
            project.configure_reference(ref);
        drag_references.clear();
        moving_reference.reset();
        composition.clear();
    }
}
// Keep native outline geometry for DGA and ordinary shape targets. Imported
// rasters and material planes use the editable brush path on the same queue.
void App::queue_figure(Document& doc, Tool tool, std::span<const P> points) {
    if (points.size() < 2)
        return;
    auto path = std::make_shared<ToolPath>();
    path->reserve(points.size());
    for (auto p : points)
        path->push_back({p.x, p.y, 1.});
    if (tool == Tool::Curve && path->size() == 2)
        tool = Tool::Line;
    const auto* plane = doc.data.active_plane();
    auto edit = options;
    edit.tool = tool;
    edit.line = keys.line;
    edit.physical_width = keys.size_unit(effective_tool, contact_subtool).value_or(options.physical_width);
    if (plane && plane->raster && plane->raster->can_edit() && (plane->ink || !can_apply_shape_outline(doc.data))) {
        edit.tool = Tool::Figure;
        edit.process = ProcessSettings::from(*recipe("studio/figures/line"));
        edit.process.input = tool == Tool::Curve      ? Form::Curve
                             : tool == Tool::Shape    ? Form::Box
                             : tool == Tool::Polyline ? Form::Polyline
                                                      : Form::Line;
        edit.process.diameter =
            edit.physical_width
                ? int(std::clamp(std::round(keys.line.pen_width_mm * owner_dpi() / 25.4), 1., double(INT_MAX)))
                : std::max(1, int(keys.line.pen_width_px));
        edit.process.millimeters = keys.line.pen_width_mm;
    }
    edit.input_path = std::move(path);
    queue_filter(std::move(edit), tool_name(effective_tool));
}
void App::local_pointer(const ui::Event& e, P p, bool tablet) {
    if (e.type == ui::Input::Down) {
        drag_selection = false;
        if (effective_tool == Tool::SelectRegion && !point_path) {
            auto cfg = process_for(effective_tool);
            const auto& area = project.active().document->region_selection;
            drag_selection = cfg.select_move && area.active() && cfg.combine == 0 && cfg.input != Form::Brush &&
                             area.contains_document(int(std::floor(p.x)), int(std::floor(p.y)));
        }
    }
    if (!drag_selection && point_input(e, p, tablet))
        return;
    if (effective_tool == Tool::Text && edit_arc(e, p))
        return;
    if ((effective_tool == Tool::Object || effective_tool == Tool::Text) && edit_lettering(e, p))
        return;
    if (effective_tool == Tool::Object && object_input(e, p))
        return;
    if (correction_input(e, p))
        return;
    if ((effective_tool == Tool::Move || effective_tool == Tool::Object || effective_tool == Tool::LightMove ||
         effective_tool == Tool::Transform) &&
        e.type != ui::Input::Down && !helper.empty()) {
        if (view_config.input == Form::Horizontal)
            p.y = helper.front().y;
        if (view_config.input == Form::Vertical)
            p.x = helper.front().x;
    }
    auto& doc = *project.active().document;
    const auto& layer = doc.data.layers.at(doc.data.current_layer);
    if (e.type == ui::Input::Down) {
        helper.clear();
        helper_pressure.clear();
        helper_axes.clear();
        helper_device = e.device;
        helper_owner = project.key(project.active_id());
        helper_drag = true;
        if (effective_tool == Tool::Move && view_config.output == Output::GridMove)
            doc.grid.enabled = true;
        if (effective_tool == Tool::Object)
            guide_hit =
                hit_guide(doc.guide, {checked(p.x), checked(p.y)}, doc.data.base.dpi, paper.w / doc.data.base.width());
        if (effective_tool == Tool::LightMove) {
            drag_references = reference_group();
            if (drag_references.empty()) {
                cancel();
                return;
            }
            moving_reference = drag_references.front().id;
        }
    }
    if (!helper_drag)
        return;
    if (drag_selection || (effective_tool == Tool::Move && view_config.output == Output::LayerMove)) {
        if (helper.empty())
            helper_move_pitch = move_pitch(p, drag_selection);
        else {
            const auto start = helper.front();
            p.x = float(start.x + movement::snap(p.x - start.x, helper_move_pitch));
            p.y = float(start.y + movement::snap(p.y - start.y, helper_move_pitch));
        }
    }
    if (!helper_owner || project.active_id() != helper_owner->id || !project.current(*helper_owner)) {
        cancel();
        message(tr("drawing_tools.the_drawing_changed_operation_canceled"));
        return;
    }
    auto pressure_value = tablet ? tablet_pressure(e) : 1.;
    if (effective_tool == Tool::Join || effective_tool == Tool::Smooth || effective_tool == Tool::Width ||
        effective_tool == Tool::Trace || effective_tool == Tool::Dust) {
        ContinuousViewPoint at{double(p.x) - layer.common.x, double(p.y) - layer.common.y};
        if (effective_tool == Tool::Trace)
            at = {double(p.x) - doc.region_selection.origin[0], double(p.y) - doc.region_selection.origin[1]};
        if (e.type == ui::Input::Down) {
            auto edit = options;
            edit.joint = keys.joint;
            edit.smooth = keys.smooth;
            keys.contact(contact_subtool, edit, effective_tool);
            capture_join_targets(edit);
            range_stroke = std::make_shared<RangeStroke>(doc, edit, effective_tool, keys, at, pressure_value,
                                                         paper.w / doc.data.base.width());
        } else if (range_stroke)
            range_stroke->append(at, pressure_value, e.type == ui::Input::Up);
        if (effective_tool == Tool::Join && range_stroke)
            join_contact(range_stroke->options, e, p, pressure_value);
    }
    if (follows_trace(effective_tool)) {
        PenAxes axes{e.tilt_x, e.tilt_y, e.rotation, e.time_ns};
        if (!helper_axes.empty() && helper.back().x == p.x && helper.back().y == p.y) {
            if (pressure_value > helper_pressure.back())
                helper_axes.back() = axes;
        } else {
            if (e.type == ui::Input::Up && tablet && !pressure_value && !helper_axes.empty()) {
                auto last = helper_axes.back();
                last.time_ns = axes.time_ns;
                axes = last;
            }
            helper_axes.push_back(axes);
        }
    }
    helper.push_back(p);
    helper_pressure.push_back(pressure_value);
    auto a = helper.front();
    if (moving_reference) {
        for (auto updated : drag_references) {
            updated.pose.x += p.x - a.x;
            updated.pose.y += p.y - a.y;
            project.configure_reference(updated);
        }
        composition.clear();
    }
    if (effective_tool == Tool::Move && view_config.output == Output::ToneMove && e.type == ui::Input::Move)
        preview_tone(a, p);
    scene().invalidate(Canvas);
    if (e.type != ui::Input::Up)
        return;
    helper_drag = false;
    if (drag_selection) {
        const auto start = a;
        cancel_helpers();
        move_art(start, p, true);
        refresh();
        return;
    }
    if (effective_tool >= Tool::Mix || shape_input(effective_tool)) {
        auto queued = process_helper(doc, effective_tool);
        cancel_helpers();
        if (!queued)
            refresh();
        return;
    }
    switch (effective_tool) {
    case Tool::Text:
        cancel_helpers();
        if (view_config.output == Output::CircularText)
            place_arc(a, p);
        else if (view_config.parameters.text_drag == 0 && std::abs(p.x - a.x) >= 2 && std::abs(p.y - a.y) >= 2) {
            type_at({std::min(a.x, p.x), std::min(a.y, p.y)});
            if (cut.page == CutPage::Type) {
                cut.fields[9] = std::to_string(int(std::lround(std::abs(p.x - a.x))));
                cut.fields[10] = std::to_string(int(std::lround(std::abs(p.y - a.y))));
                cut.text_layout.options.wrap = true;
            }
        } else if (view_config.input == Form::Box && std::abs(p.y - a.y) >= 1) {
            const auto points = std::abs(p.y - a.y) * 72. / doc.data.base.dpi;
            view_config.view.text_size = unsigned(std::clamp(std::round(points), 1., 2048.));
            type_at({std::min(a.x, p.x), std::min(a.y, p.y)});
        } else
            type_at(a);
        return;
    case Tool::Wand: {
        const auto result = solve_selection_wand(doc.data, doc.region_selection, {std::floor(a.x), std::floor(a.y)},
                                                 keys.wand, options.physical_width);
        check(result);
        if (result.solved && result.mask)
            select_region(
                combine_selection_mask(doc.region_selection,
                                       SelectionCombine(keys.selection_mode(effective_tool, keys.wand.create_type,
                                                                            selection_contact_action)),
                                       doc.data.base.width(), doc.data.base.height(), result.bounds, *result.mask),
                tool_name(Tool::Wand));
        break;
    }
    case Tool::Trace:
        if (range_stroke && range_stroke->trace && range_stroke->trace->finished()) {
            auto& trace = *range_stroke->trace;
            select_region(combine_selection_mask(doc.region_selection,
                                                 SelectionCombine(keys.selection_mode(
                                                     effective_tool, keys.wand.create_type, selection_contact_action)),
                                                 doc.data.base.width(), doc.data.base.height(), trace.commit_bounds(),
                                                 trace.mask()),
                          tool_name(Tool::Trace));
        }
        break;
    case Tool::Dust:
        if (range_stroke) {
            const auto& mask = range_stroke->coverage_mask();
            const auto bounds = mask.extent({0, 0, mask.width(), mask.height()});
            auto plane = doc.data.active_plane();
            if (bounds.width && bounds.height && plane && plane->raster) {
                auto selection = raster_selection(doc, layer, *plane->raster);
                check(doc.apply_dust_tool(keys.dust, range_stroke->options.physical_width, bounds, &mask, {}, selection,
                                          tool_name(Tool::Dust)));
            }
        }
        break;
    case Tool::Object:
        edit_guide(p);
        break;
    case Tool::Transform:
        transform_selection(a, p);
        break;
    case Tool::Curve:
    case Tool::Polyline:
        queue_figure(doc, effective_tool, helper);
        break;
    case Tool::Shape:
    case Tool::Line:
        queue_figure(doc, effective_tool, std::array{a, p});
        break;
    case Tool::Smooth:
    case Tool::Join:
    case Tool::Width:
        if (range_stroke) {
            auto mask = range_stroke->mask;
            auto edit = range_stroke->options;
            edit.range = mask;
            edit.range_bounds = mask->extent({0, 0, mask->width(), mask->height()});
            end_join(&edit);
            cancel_helpers();
            if (edit.range_bounds.width && edit.range_bounds.height)
                queue_filter(std::move(edit), tool_name(effective_tool));
            return;
        }
        break;
    case Tool::Move:
        if (view_config.output == Output::GridMove || view_config.output == Output::ToneMove) {
            try {
                move_pattern(doc, a, p);
            } catch (...) {
                cancel_helpers();
                throw;
            }
            cancel_helpers();
            if (view_config.output == Output::GridMove) {
                scene().invalidate(Canvas);
                rebuild = true;
            } else
                refresh();
            return;
        } else
            move_art(a, p, false);
        break;
    case Tool::LightMove:
        drag_references.clear();
        moving_reference.reset();
        break;
    case Tool::SelectLine:
    case Tool::Rectangle:
        if (effective_tool == Tool::SelectLine && view_config.input == Form::Drag)
            helper.front() = p;
        select(*this, helper, effective_tool, strokes.spatial(project).get());
        break;
    default:
        break;
    }
    if (gesture) {
        cancel_helpers();
        return;
    }
    if (doc.data.current_layer >= 0 && doc.data.layers.at(doc.data.current_layer).family == 0x22100000 &&
        effective_tool == Tool::Move)
        request_shadow();
    cancel_helpers();
    refresh();
    message(tool_name(effective_tool) + " · " + project.active().name);
    if (pending_return)
        return_preview();
}
void App::update_ants(Clock::time_point now) {
    if (!show_selection || selection_damage.empty() || !scene().contains(Canvas) || !project.active_id() ||
        project.blank() || playing || motion || !project.active().document->region_selection.active() ||
        preferences_.liquid.reduce_motion || now < dash_tick)
        return;
    dash_tick = now + std::chrono::milliseconds(80);
    dash_phase = (dash_phase + 1) % 8;
    auto damage = selection_damage;
    auto canvas = scene().bounds(Canvas);
    damage.x -= canvas.x;
    damage.y -= canvas.y;
    scene().invalidate(Canvas, damage);
}
void App::paint_helpers(ui::Painter& p) {
    if (!project.active_id() || project.blank() || paper.empty())
        return;
    auto& doc = *project.active().document;
    auto scale = paper.w / doc.data.base.width();
    auto to_screen = [&](P v) { return paper_transform.map({paper.x + scale * v.x, paper.y + scale * v.y}); };
    auto rectangle = [&](P a, P b, ui::Color color) {
        auto x = to_screen(a), y = to_screen({b.x, a.y}), z = to_screen(b), w = to_screen({a.x, b.y});
        p.line(x, y, color);
        p.line(y, z, color);
        p.line(z, w, color);
        p.line(w, x, color);
    };
    if (!playing && doc.grid.enabled)
        draw_grid(p, doc, scale);
    if ((helper_drag && effective_tool == Tool::Text) || (!playing && keys.target(options.tool) == Tool::Text))
        draw_text_circle(p, scale);
    if (!drag_selection)
        paint_guide(p);
    if (point_path)
        paint_points(p);
    paint_selection_tools(p);
    paint_objects(p);
    if (!playing && !motion && !free_transform)
        paint_lettering_controls(p);
    selection_damage = {};
    if (show_selection && doc.region_selection.active()) {
        const auto& selected = doc.region_selection;
        auto b = selected.document_bounds();
        auto gen = doc.region_selection_generation();
        if (!selection_mask || selection_owner != project.active_id() || selection_generation != gen) {
            selection_owner = project.active_id();
            selection_generation = gen;
            if (selected.state == SelectionLayerState::Mask || selected.state == SelectionLayerState::VectorIndicated) {
                selection_mask = coverage(b, [&](int x, int y) { return selected.contains_document(x, y); });
            } else
                selection_mask = coverage({0, 0, 1, 1}, [](int, int) { return true; });
        }
        ui::Rect r{paper.x + b.x * scale, paper.y + b.y * scale, b.width * scale, b.height * scale};
        if (drag_selection && helper.size() > 1) {
            r.x += (helper.back().x - helper.front().x) * scale;
            r.y += (helper.back().y - helper.front().y) * scale;
        }
        if (!r.empty() && selection_mask) {
            selection_damage =
                paper_transform.bounds(r).inset(-2).clipped(canvas_is_root ? scene().viewport() : canvas_input);
            p.mask_outline(r, selection_mask, paper_transform, float(dash_phase));
        }
    } else
        selection_mask.reset();
    if (correction) {
        paint_correction(p);
        paint_join_feedback(p);
        return;
    }
    if (helper.empty())
        return;
    if (effective_tool >= Tool::Mix || shape_input(effective_tool))
        return;
    auto a = helper.front(), b = helper.back();
    if (effective_tool == Tool::Transform || effective_tool == Tool::Object || effective_tool == Tool::Wand)
        return;
    if (effective_tool == Tool::Rectangle || effective_tool == Tool::Shape ||
        (effective_tool == Tool::Text && view_config.output == Output::PlaceText &&
         (view_config.input == Form::Box || view_config.parameters.text_drag != 2)))
        rectangle(a, b, blue);
    else if (effective_tool == Tool::Line || effective_tool == Tool::Move || effective_tool == Tool::LightMove)
        p.line(to_screen(a), to_screen(b), blue, 1.6f);
    else if (effective_tool == Tool::Curve) {
        auto c = helper[helper.size() / 2];
        auto cfg = ProcessSettings::from(*native_output(Tool::Curve));
        auto curves = construct_paths(std::array{ToolPoint{a.x, a.y}, ToolPoint{c.x, c.y}, ToolPoint{b.x, b.y}}, cfg);
        const auto& path = curves.front();
        for (std::size_t i = 1; i < path.size(); ++i)
            p.line(to_screen({float(path[i - 1].x), float(path[i - 1].y)}),
                   to_screen({float(path[i].x), float(path[i].y)}), blue, 1.6f);
    } else if (effective_tool != Tool::SelectLine) {
        bool range = effective_tool == Tool::Smooth || effective_tool == Tool::Join || effective_tool == Tool::Width ||
                     effective_tool == Tool::Trace || effective_tool == Tool::Dust;
        if (range) {
            // Every stamp contributes to a single coverage mask. Retracing a
            // region never increases the opacity or hides the drawing below.
            if (!range_stroke)
                return;
            const auto origin = range_stroke->origin;
            for (auto& [coord, block] : range_stroke->blocks) {
                const auto b = block.area;
                if (!block.image)
                    block.image = coverage(b, [&](int x, int y) { return range_stroke->coverage_mask().test(x, y); });
                mask_preview = block.image;
                ui::Rect r{paper.x + (b.x + origin.x) * scale, paper.y + (b.y + origin.y) * scale, b.width * scale,
                           b.height * scale};
                p.transformed_image(r, block.image, paper_transform, ui::Color::rgb(0x3978e8, .3f),
                                    ui::Sampling::Nearest);
            }
            paint_join_feedback(p);
        } else
            for (std::size_t i = 1; i < helper.size(); ++i)
                p.line(to_screen(helper[i - 1]), to_screen(helper[i]), blue, 1.25f);
    }
}
void App::new_from_clipboard() {
    if (opening.valid() || dialog || gesture || helper_drag || dragging || motion || autosave.quit)
        return;
    try {
        const auto own = clipboard && media::clipboard_revision() == clipboard_at_copy ? clipboard : nullptr;
        auto read = own ? media::ClipboardReader{} : media::clipboard_image();
        if (!read && !own) {
            message(tr("picture.noImage"));
            return;
        }
        if (file_view.standalone)
            show_files(false);
        close_popup_panel();
        auto title = tr("picture.pasted");
        message(tr("reference.loading"));
        opening = std::async(std::launch::async, [own, read = std::move(read), title, options = opts.open] {
            DocumentData data;
            if (own) {
                const auto capture = own->capture_frame;
                if (!own->layers || own->layers->empty() || capture.width <= 0 || capture.height <= 0)
                    throw std::invalid_argument("picture.noImage");
                const auto dpi = own->layers->front().common.resolution;
                auto page = make_document(capture.width, capture.height, 32, dpi > 0 ? dpi : 144.);
                if (own->stack && !own->stack->groups.empty()) {
                    page.layers.clear();
                    page.current_layer = -1;
                    selection_copy_detail::append_stack(page, *own);
                } else {
                    auto imported = prepare_plain_paste(page, *own);
                    if (!imported.floating)
                        throw std::invalid_argument("picture.noImage");
                    page.layers = prepare_pasted_layers(page, *imported.floating);
                }
                page.dga = true;
                PreviewOptions display;
                display.drawing_plane_inks = display.drawing_vector_antialias = true;
                PreviewScene scene(page, nullptr, {}, display);
                data = make_document(capture.width, capture.height, 32, page.base.dpi);
                auto& pixels = *data.active_plane()->raster;
                for (int y = 0; y < capture.height; y += 128) {
                    auto strip = scene.render_layers({0, y, capture.width, std::min(128, capture.height - y)});
                    for (int v = y; v < std::min(capture.height, y + 128); ++v)
                        for (int x = 0; x < capture.width; ++x) {
                            auto c = light_table_straight(strip.pixel(x, v));
                            if (c.a)
                                pixels.set_pixel(x, v, Pixel::rgba8(c.r, c.g, c.b, c.a));
                        }
                }
            } else {
                auto image = read();
                if (!image)
                    throw std::invalid_argument("picture.noImage");
                data = media::reference_pixels(*image);
            }
            data.layers.front().common.name = ascii("Image");
            data.active_plane()->pixels_changed = true;
            return Project::picture(std::move(data), title, true, options);
        });
        rebuild = true;
    } catch (const std::exception& e) {
        message(tr(e.what()));
    }
}
bool App::edit_command(std::string_view command) {
    if (clipboard_work.valid()) {
        deferred.emplace_back([this, action = std::string(command)] { edit_command(action); });
        return true;
    }
    if (!project.editable() || gesture || helper_drag || opening.valid())
        return false;
    auto& doc = *project.active().document;
    auto& data = doc.data;
    if (command == "EDIT_FILL_AREA" || command == "EDIT_ADVANCED_FILL") {
        fill_area(command == "EDIT_ADVANCED_FILL");
        return true;
    }
    if ((command == "EDIT_CLEAR" || command == "EDIT_CUT" || command == "EDIT_SELECTPASTE" ||
         command == "EDIT_JOINTLINE" || command == "FILTER_DUST") &&
        !artwork_visible()) {
        message(tr("layers.hiddenTarget"));
        return true;
    }
    if (queue_clipboard(command))
        return true;
    const bool mixed = !checked_art().empty();
    const bool implicit = !doc.region_selection.active() &&
                          (preferences_.implicit_canvas || (mixed && command == "EDIT_COPY"));
    // Do not publish a synthetic selection or make Select All a separate
    // history item. Only commit the changed artwork from the private copy.
    const bool drawing_plane =
        data.dga && data.active_plane() && !data.active_plane()->raster &&
        (data.active_plane()->family == 0x21210001u || data.active_plane()->family == 0x21220001u);
    const bool line_clipboard = drawing_plane && (command == "EDIT_COPY" || command == "EDIT_CUT");
    const bool whole_lines = drawing_plane && !(preferences_.line_selection & 1u);
    if ((implicit || mixed || line_clipboard || whole_lines ||
         (drawing_plane && doc.region_selection.state == SelectionLayerState::FullPlane)) &&
        (command == "EDIT_CLEAR" || command == "EDIT_COPY" || command == "EDIT_CUT") &&
        (implicit || doc.region_selection.active()) && !doc.has_floating_selection()) {
        const bool copying = command != "EDIT_CLEAR", remove = command != "EDIT_COPY";
        auto targets = selected_art(data, checked_art(), remove ? ArtUse::Clear : ArtUse::Clipboard);
        auto area = implicit ? full_selection(data.base.width(), data.base.height()) : doc.region_selection;
        std::shared_ptr<const SelectionCopyPacket> packet;
        if (copying && !remove && area.state == SelectionLayerState::FullPlane && !doc.vector_indication_active &&
            area.origin == std::array<int, 2>{} && area.bounds == Rect{0, 0, data.base.width(), data.base.height()}) {
            const auto& checks = checked_art();
            packet = selection_copy_detail::copy_stack(data, targets, checks.layers, checks.groups);
        }
        if (!packet && targets.empty()) {
            message(tr("transform.locked"));
            return true;
        }
        const auto flags = data.dga && !implicit && area.state != SelectionLayerState::FullPlane
                               ? preferences_.line_selection
                               : 0x321u;
        area.vector_flags = flags;
        if (!copying && data.dga && area.state == SelectionLayerState::FullPlane && !doc.vector_indication_active &&
            std::ranges::all_of(targets, [&](const auto& row) {
                const auto& owner = data.layers.at(row.first);
                if ((owner.family != 0x22100000 && owner.family != 0x24400000) || !owner.common.runtime_operable)
                    return false;
                return std::ranges::all_of(row.second, [&](auto index) {
                    const auto& plane = owner.planes.at(index);
                    return !plane.raster && (plane.family == 0x21210001 || plane.family == 0x21220001) &&
                           plane.common.opacity_mode != 4;
                });
            })) {
            auto edit = options;
            edit.tool = Tool::Rectangle;
            edit.clear_selection = edit.implicit_full = true;
            edit.targets = std::make_shared<const ArtTargets>(std::move(targets));
            edit.clear_flags = flags;
            edit.range_bounds = {0, 0, data.base.width(), data.base.height()};
            queue_filter(std::move(edit), tr("key_manager.clear_selected_area"));
            return true;
        }
        auto prepare = [&](Document& temp) {
            temp.region_selection = area;
            temp.application_vector_selection_flags = flags;
            mark_art(temp.data, targets);
            if (!(flags & 1u)) {
                for (const auto& [i, planes] : targets) {
                    auto& layer = temp.data.layers.at(i);
                    if (layer.family != 0x22100000 && layer.family != 0x24400000)
                        continue;
                    layer = marked_drawing(data.base, std::move(layer), planes, area);
                    temp.vector_indication_active |= layer.common.flags[3] != 0;
                }
            }
        };
        if (copying && !packet) {
            Document target(data);
            prepare(target);
            SelectionCopyOptions how;
            how.explicit_planes = true;
            if (mixed)
                how.copy_paint_and_line = 0;
            packet = selection_copy_detail::bind_selection(data, checked_art().groups, target.copy_selection(how, {}));
            if (!packet || !packet->layers || packet->layers->empty()) {
                message(tr("drawing_tools.this_area_cannot_be_copied"));
                return true;
            }
        }
        if (remove) {
            Document temp(data);
            prepare(temp);
            auto cleared = execute_clear_menu(temp, ClearMenuOptions{flags});
            check(cleared);
            if (cleared.storage_changed) {
                if (temp.vector_indication_active)
                    temp.clear_vector_indications();
                restore_art_marks(temp.data, data);
                doc.transact(
                    tr(copying ? "drawing_tools.cut" : "key_manager.clear_selected_area"),
                    [&](auto& next) { next = std::move(temp.data); }, HistorySelection::PreserveCurrent);
            }
        }
        if (copying) {
            clipboard = std::move(packet);
            clipboard_at_copy = media::clipboard_revision();
            message(tr("drawing_tools.selection_copied_paste_into_another_drawing_to_transfer"));
        }
        refresh();
        return true;
    }
    if (command == "EDIT_SELECTALL")
        select_region(full_selection(data.base.width(), data.base.height()), tr("drawing_tools.select_all"));
    else if (command == "EDIT_DESELECT") {
        if (doc.region_selection.active())
            select_region(cleared_selection(), tr("drawing_tools.deselect"));
    } else if (command == "EDIT_SELECTINVERT")
        doc.invert_region_selection(tr("drawing_tools.invert_selection"));
    else if (command == "EDIT_CLEAR") {
        if (!doc.region_selection.active()) {
            message(tr("drawing_tools.select_an_area_to_clear"));
            return true;
        }
        auto* plane = data.active_plane();
        if (!plane)
            return false;
        auto& layer = data.layers.at(data.current_layer);
        if (!layer.common.flags[1] || layer.common.flags[0] || plane->common.flags[0] || !plane->common.flags[1] ||
            layer.opaque || plane->opaque) {
            message(tr("drawing_tools.operation_unavailable_on_this_plane"));
            return true;
        }
        // Native Clear enumerates selection flags. New sheets can have a
        // current drawing plane without a marked owner until the Layers panel
        // is clicked for the first time. Give it the same target either way.
        if (!layer.common.flags[2] || !plane->common.flags[2]) {
            for (auto& other : data.layers)
                other.common.flags[2] = 0;
            layer.common.flags[2] = 1;
            for (auto& child : layer.planes)
                child.common.flags[2] = 0;
            plane->common.flags[2] = 1;
        }
        // Whole-line commands use the marked, isolated projection above.
        // A spatial delete keeps the indexed partial-stroke path.
        auto flags = doc.application_vector_selection_flags.value_or(doc.region_selection.vector_flags);
        if (plane->family == 0x21210001u || plane->family == 0x21220001u)
            flags = 0x321u;
        auto target = std::to_string(data.current_layer + 1) + "." + std::to_string(layer.current_plane + 1);
        bool changed = false;
        if (data.dga && (layer.family == 0x22100000u || layer.family == 0x24400000u) && !plane->raster) {
            auto edit = options;
            edit.tool = Tool::Rectangle;
            edit.clear_selection = true;
            edit.clear_flags = flags;
            edit.range_bounds = doc.region_selection.document_bounds();
            edit.range_bounds.x -= layer.common.x;
            edit.range_bounds.y -= layer.common.y;
            if (doc.region_selection.state == SelectionLayerState::FullPlane)
                edit.range_bounds = {0, 0, layer.common.width, layer.common.height};
            queue_filter(std::move(edit), tr("key_manager.clear_selected_area"));
            return true;
        } else {
            auto removed = execute_clear_menu(doc, ClearMenuOptions{flags});
            check(removed);
            changed = removed.storage_changed;
        }
        message(tr(changed ? "drawing_tools.cleared_layer" : "drawing_tools.clear_empty") + target);
    } else if (command == "FILTER_DUST") {
        DustSettings setting{DustMode(keys.dust.dust_type), keys.dust.size_mm, keys.dust.size_px,
                             keys.size_unit(Tool::Dust).value_or(options.physical_width)};
        auto applied = doc.apply_dust_filter(setting, {}, tr("key_manager.remove_dust"));
        if (!applied.error.empty())
            throw std::runtime_error(applied.error);
        if (!applied.applied())
            message(tr("drawing_tools.operation_unavailable_on_this_plane"));
    } else if (command == "EDIT_JOINTLINE") {
        const auto* slot = keys.slot(keys.current(Tool::Join));
        check(execute_joint_line_menu(doc, slot && slot->target() == Tool::Join ? slot->options.joint : keys.joint,
                                      keys.size_unit(Tool::Join).value_or(options.physical_width)));
    } else if (command == "EDIT_COPY" || command == "EDIT_CUT") {
        if (!doc.region_selection.active())
            return false;
        select_if_unmarked(data);
        auto packet = command == "EDIT_COPY" ? doc.copy_selection() : doc.cut_clipboard({}, tr("drawing_tools.cut"));
        if (!packet) {
            message(tr("drawing_tools.this_area_cannot_be_copied"));
            return true;
        }
        clipboard = std::move(packet);
        clipboard_at_copy = media::clipboard_revision();
        message(tr("drawing_tools.selection_copied_paste_into_another_drawing_to_transfer"));
    } else if (command == "EDIT_PASTE" || command == "EDIT_SELECTPASTE") {
        if (!clipboard) {
            message(tr("drawing_tools.copy_something_in_studio_first"));
            return true;
        }
        if (command == "EDIT_PASTE") {
            doc.paste_settled(*clipboard, tr("drawing_tools.paste_new"));
            art_checks.erase(project.active_id());
        } else {
            if (!data.active_plane())
                return false;
            FloatingTarget target{std::size_t(data.current_layer),
                                  std::size_t(data.layers[data.current_layer].current_plane)};
            doc.paste_settled(*clipboard, tr("drawing_tools.paste_to_current_plane"), &target);
        }
        resolve_tool();
    } else
        return false;
    refresh();
    return true;
}
}  // namespace retas::studio
