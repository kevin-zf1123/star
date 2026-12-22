#include "retas/capacity.hpp"
#include "vector_native_mask_scope.hpp"
#include "geometry/vector_temporary_coordinates.hpp"
#include "vector_polyline_outline.hpp"
#include "vector_polyline_paint.hpp"
#include "vector_tool_output_admission.hpp"
#include "edit/vector_line_paint_convert.hpp"
#include "edit/vector_line_selection.hpp"
#include "edit/vector_line_selected_copy.hpp"
#include "../tools/vector/vector_eraser_point_trim.hpp"
#include "edit/vector_fill_boundary.hpp"
#include "render/vector_mask_render.hpp"
#include "geometry/vector_mask_contour.hpp"
#include "geometry/vector_mask_region.hpp"
#include "retas/vector_path_builder.hpp"
#include "retas/vector_color_metadata.hpp"
#include <bit>
#include "../document/vector_draw_history.hpp"
#include "../document/modal_document_guard.hpp"
#include <map>

namespace retas::vector_polyline_outline_detail {
namespace {
using namespace vector_graph_detail;
bool vert(unsigned f) {
    return f == 0x21210001 || f == 0x21220001;
}
bool pure(unsigned f) {
    return f == 0x21110001 || f == 0x21120001;
}
bool paint(unsigned f) {
    return f == 0x22100001 || f == 0x22100002;
}
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("PLLN vector outline cancelled");
}
P point(PolylineRawPoint p) {
    if (std::abs(std::int64_t(p.x)) > 134217727 || std::abs(std::int64_t(p.y)) > 134217727)
        throw std::invalid_argument("PLLN persistent point exceeds native endpoint domain");
    return {p.x, p.y};
}
P mid(P a, P b) {
    const auto half = [](int x, int y) {
        const auto sum = std::int64_t(x) + y;
        if (sum < INT32_MIN || sum > INT32_MAX)
            throw std::invalid_argument("PLLN native midpoint exceeds signed32");
        return int(sum >= 0 ? sum / 2 : -((-sum + 1) / 2));
    };
    return {half(a.x, b.x), half(a.y, b.y)};
}
void metadata(const Layer& l, Resources& r, bool drawing = false, std::stop_token stop = {}) {
    if (l.planes.size() > retas::capacity::count)
        throw std::length_error("PLLN vector sibling limit");
    std::uint64_t wire{}, bytes = sizeof(Layer) + l.common.name.size() + l.common.suffix.size() + l.suffix.size() +
                                  l.plane_suffix.size() + l.opaque_record.size();
    charge(wire, l.specific.size(), retas::capacity::section, "PLLN vector input wire limit");
    for (const auto& p : l.planes) {
        charge(wire, p.specific.size(), retas::capacity::section, "PLLN vector input wire limit");
        charge(bytes,
               sizeof(Plane) + p.common.name.size() + p.common.suffix.size() + p.suffix.size() + p.opaque_record.size(),
               retas::capacity::counter, "PLLN vector metadata limit");
    }
    charge(r.storage, 4 * bytes + 16 * wire + 4096 * 512, retas::capacity::bytes, "PLLN vector staging storage limit");
    charge(r.work, drawing ? drawing_parse_work(l, stop) : 8 * wire, retas::capacity::counter,
           "PLLN vector parse work limit");
}
void counts(const VectorLineArchive& a, const Layer& l, Resources& r, const VectorPaintArchive* p = nullptr) {
    r.wire = l.specific.size();
    r.nodes = a.vertices.size() + a.scales.size() + a.subcurves.size() + a.models.size() + a.crosspoints.size() +
              a.lines.size();
    r.references = 0;
    for (const auto& v : a.vertices)
        r.references += v.value.subcurves.size();
    for (const auto& s : a.subcurves)
        r.references += s.value.scales.size();
    for (const auto& m : a.models) {
        r.references += m.value.subcurves.size();
        for (int cp : m.value.crosspoints)
            r.references += cp >= 0;
    }
    for (const auto& lc : a.lines)
        r.references += lc.value.members.size();
    if (p) {
        r.nodes += p->loops.size() + p->regions.size() + p->faces.size() + p->gradnodes.size() + p->gradations.size() +
                   p->textures.size();
        r.references += p->border.vertices.size() + p->border.models.size() + p->border.regions.size();
        for (const auto& region : p->regions)
            r.references += region.value.outer.members.size() + region.value.holes.size() + region.value.faces.size();
        for (const auto& loop : p->loops)
            r.references += loop.value.members.size();
    }
    for (const auto& child : l.planes) {
        charge(r.wire, child.specific.size(), retas::capacity::section, "PLLN vector wire limit");
        if (vert(child.family)) {
            const auto t = vector_line_plane_topology(child);
            r.references += t.vertices.size() + t.models.size() + t.lines.size();
        } else if (pure(child.family))
            r.references += vector_line_plane_references(child).size();
        else if (p && paint(child.family)) {
            vector_material_detail::PaintLists lists(child);
            for (const auto& ids : lists.ids)
                r.references += ids.size();
        }
    }
    if (r.wire > retas::capacity::section)
        throw std::length_error("PLLN vector graph budget exceeded");
}
int vertex(Editor& e, P p) {
    const int id = e.create(e.a.vertices, 0, VectorVertex{p.x, p.y, {}});
    e.owner.vertices.push_back(id);
    e.reference();
    return id;
}
int model(Editor& e, int lc, unsigned flags) {
    VectorModelCurve m;
    m.flags = flags;
    m.line = lc;
    m.targets = {-1, -1};
    m.crosspoints = {-1, -1};
    const int id = e.create(e.a.models, 3, std::move(m));
    e.owner.models.push_back(id);
    e.reference();
    return id;
}
void subcurve(Editor& e, int mc, int a, int b, P c) {
    const int id = e.create(e.a.subcurves, 2, VectorSubcurve{a, b, c.x, c.y, mc, {}});
    e.model(mc).subcurves.push_back(id);
    e.vertex(a).subcurves.push_back(id);
    e.vertex(b).subcurves.push_back(id);
    e.reference(3);
}
void member(Editor& e, int lc, int mc) {
    e.line(lc).members.push_back({mc, 1});
    e.reference();
}
VectorCrosspoint descriptor(const VectorEndpointProfile& p) {
    VectorCrosspoint out;
    out.words[0] = p.first_kind;
    out.words[1] = p.second_kind;
    out.words[2] = std::bit_cast<std::uint32_t>(p.first_trim);
    out.words[3] = std::bit_cast<std::uint32_t>(p.second_trim);
    const auto xy = [&](int at, VectorPoint q) {
        out.words[std::size_t(at)] = std::bit_cast<std::uint32_t>(std::int32_t(integer(q.x)));
        out.words[std::size_t(at + 1)] = std::bit_cast<std::uint32_t>(std::int32_t(integer(q.y)));
    };
    xy(4, p.point0);
    xy(6, p.control0);
    xy(8, p.middle);
    xy(10, p.control1);
    xy(12, p.point2);
    return out;
}
void seam(Editor& e, int lc, std::span<const PolylineRawPoint> points, float width, bool closed) {
    // 55B4E0's linear arm alone calls5B4470 after5B7D70. Use the existing
    // primary-derived seam arithmetic, while persistent identities come only
    // from this Editor's native allocation sequence, never its dense carrier.
    if (!closed && points.front() != points.back())
        return;
    charge(e.storage, points.size() * 1536, retas::capacity::bytes, "PLLN seam preparation storage limit");
    e.budget.charge(points.size() * 512);
    std::vector<VectorPoint> raw;
    raw.reserve(points.size());
    for (auto p : points)
        raw.push_back({double(p.x), double(p.y)});
    const auto contour = build_vector_linear_path_contour(raw, width, e.line(lc).color, closed, e.budget.stop);
    if (contour.profiles.empty() || !contour.profiles.front().start || !contour.profiles.back().end)
        return;
    const auto apply = [&](int mc, int lane, const VectorEndpointProfile& profile) {
        int id = e.model(mc).crosspoints[std::size_t(lane)];
        if (id < 0) {
            id = e.create(e.a.crosspoints, 4, descriptor(profile));
            e.model(mc).crosspoints[std::size_t(lane)] = id;
            e.reference();
        } else
            e.value(e.a.crosspoints, id) = descriptor(profile);
        e.model(mc).flags |= lane ? 0x20u : 0x10u;
    };
    apply(e.line(lc).members.front().model, 0, *contour.profiles.front().start);
    apply(e.line(lc).members.back().model, 1, *contour.profiles.back().end);
}
int append(Editor& e, const PolylineToolSettings& settings, std::span<const PolylineRawPoint> points, float width,
           std::size_t plane, std::map<int, std::size_t> planes) {
    if (points.size() < 2 || points.size() > retas::capacity::count)
        throw std::invalid_argument("PLLN vector requires bounded materialized points");
    for (auto p : points) {
        e.budget.charge();
        (void)point(p);
    }
    VectorLine style;
    style.half_width_bits = std::bit_cast<std::uint32_t>(width);
    style.color = settings.pen_color;
    const int lc = e.new_line(style);
    planes.emplace(lc, plane);
    if (settings.curve) {
        // 55B4E0 curve arm: allocate LC then MC, then first midpoint. Open
        // input allocates its original first point AFTER that midpoint.
        const int mc = model(e, lc, 2);
        const P first = point(points[0]), first_mid = mid(first, point(points[1]));
        int at = vertex(e, first_mid);
        if (!settings.close_shape) {
            const int start = vertex(e, first);
            subcurve(e, mc, start, at, mid(first, first_mid));
        }
        P previous = point(points[1]);
        for (std::size_t i = 2; i < points.size(); ++i) {
            const P next = point(points[i]), end = mid(previous, next);
            const auto& live = e.vertex(at);
            if (P{live.x, live.y} != end) {
                const int v = vertex(e, end);
                subcurve(e, mc, at, v, previous);
                at = v;
            }
            previous = next;
        }
        if (settings.close_shape) {
            const P end = mid(previous, first);
            auto live = e.vertex(at);
            if (P{live.x, live.y} != end) {
                const int v = vertex(e, end);
                subcurve(e, mc, at, v, previous);
                at = v;
            }
            live = e.vertex(at);
            if (P{live.x, live.y} != first_mid) {
                const int v = vertex(e, first_mid);
                subcurve(e, mc, at, v, first);
            }
        } else {
            const auto live = e.vertex(at);
            if (P{live.x, live.y} != previous) {
                const int v = vertex(e, previous);
                subcurve(e, mc, at, v, mid({live.x, live.y}, previous));
            }
        }
        if (e.model(mc).subcurves.empty()) {
            for (int id : e.owner.vertices)
                if (e.vertex(id).subcurves.empty()) {
                    Editor::remove(e.owner.vertices, id);
                    e.erase(e.a.vertices, 0, id);
                    break;
                }
            Editor::remove(e.owner.models, mc);
            e.erase(e.a.models, 3, mc);
            Editor::remove(e.owner.lines, lc);
            e.erase(e.a.lines, 5, lc);
            return -1;
        }
        member(e, lc, mc);
        normalize(e, lc, planes);
    } else {
        int at = vertex(e, point(points.front()));
        const auto edge = [&](P end) {
            const int v = vertex(e, end), mc = model(e, lc, 15);
            const auto start = e.vertex(at);
            if (P{start.x, start.y} == end)
                throw std::invalid_argument("PLLN collapsed linear span");
            subcurve(e, mc, at, v, mid({start.x, start.y}, end));
            member(e, lc, mc);
            at = v;
        };
        for (std::size_t i = 1; i < points.size(); ++i)
            edge(point(points[i]));
        if (settings.close_shape)
            edge(point(points.front()));
        vector_edit_detail::rebuild_line_endpoints(e.a, e.layer, lc, planes, e.wire, e.nodes, e.refs, e.storage,
                                                   e.budget.work, e.budget.stop, e.indexed_lookup ? &e : nullptr);
        e.slots[4].reset();
        seam(e, lc, points, width, settings.close_shape != 0);
        e.cache(lc, true);
    }
    return std::ranges::find(e.a.lines, lc, &VectorPoolRecord<VectorLine>::index) == e.a.lines.end() ? -1 : lc;
}
Rect damage(VectorBounds box, bool selected = false, bool drawing = false) {
    const int padding = selected || drawing ? 1 : 2;
    const int raw = drawing && !selected ? 16 : 0;
    const auto x = (std::int64_t(box.left) - raw) / 16 - padding, y = (std::int64_t(box.top) - raw) / 16 - padding;
    const auto r = (std::int64_t(box.right) + raw) / 16 + padding + 1,
               b = (std::int64_t(box.bottom) + raw) / 16 + padding + 1;
    return {integer(double(x)), integer(double(y)), integer(double(r - x)), integer(double(b - y))};
}
Layer factory(const Layer& target) {
    Layer l;
    l.family = 0x20000200;
    l.common = target.common;
    l.current_plane = 0;
    Plane p;
    p.family = 0x21210001;
    p.common = target.common;
    p.common.resolution = binary64(p.common.resolution * 16);
    p.common.width = p.common.height = p.common.depth = 0;
    Writer top, lines, w;
    top.i32(0);
    top.i32(0);
    lines.i32(0);
    w.section(top.data);
    w.section(lines.data);
    p.specific = w.data;
    l.planes = {p};
    return l;
}
}  // namespace
bool line_target(const DocumentData& d) noexcept {
    if (d.current_layer < 0 || d.current_layer >= int(d.layers.size()) || !d.active_plane())
        return false;
    const auto& l = d.layers[std::size_t(d.current_layer)];
    return ((l.family == 0x22100000 || l.family == 0x24400000) && vert(d.active_plane()->family)) ||
           ((l.family == 0x21200000 || l.family == 0x20800000) && pure(d.active_plane()->family));
}
void admit_line_capture(const DocumentData& d, const FrozenVectorLineSelection* selection) {
    vector_polyline_detail::admit_capture(d);
    if (!line_target(d))
        throw std::invalid_argument("PLLN Line capture requires actual vector Line target");
    const auto& target = d.layers[std::size_t(d.current_layer)];
    const bool drawing = d.dga && drawing_owner(target);
    vector_tool_output_detail::admit_metadata(target, drawing ? vector_tool_output_detail::PaintProfile::StylosDrawing
                                                              : vector_tool_output_detail::PaintProfile::Normal);
    Resources r;
    vector_polyline_detail::reserve_document_snapshots(d, r.storage);
    metadata(target, r, drawing);
    if (selection) {
        if (selection->selection_document_dpi() != d.base.dpi)
            throw std::invalid_argument("PLLN frozen Line selection DPI mismatch");
        (void)vector_line_selection_detail::reserve_line_selection_scope(*selection, {target.common.x, target.common.y},
                                                                         r.storage, r.work);
    }
}
TemporaryPolyline make_source(const Layer& target, const PolylineToolSettings& settings,
                              std::span<const PolylineRawPoint> points, bool metric, const BaseInfo& page, Resources& r,
                              std::stop_token stop, StylosInputPlatform platform) {
    TemporaryPolyline out;
    out.owner = factory(target);
    vector_temporary_detail::retag(out.owner, target.common, page);
    out.archive.high_water.fill(-1);
    out.owner.specific = encode_vector_line_archive(out.archive);
    const float width = vector_path_raw_half_width(page.dpi, settings.pen_width_mm, settings.pen_width_px, metric);
    std::vector<PolylineRawPoint> mapped;
    const auto dx = std::int64_t(target.common.x) - out.owner.common.x,
               dy = std::int64_t(target.common.y) - out.owner.common.y;
    if (dx || dy) {
        charge(r.storage, points.size() * sizeof(PolylineRawPoint), retas::capacity::bytes,
               "PLLN mapped packet storage limit");
        charge(r.work, points.size(), retas::capacity::counter, "PLLN mapped packet work limit");
        mapped.reserve(points.size());
        for (auto p : points)
            mapped.push_back(
                {integer(double(std::int64_t(p.x) + dx * 16)), integer(double(std::int64_t(p.y) + dy * 16))});
        points = mapped;
    }
    counts(out.archive, out.owner, r);
    Editor e(out.archive, nullptr, out.owner, 0, r.wire, r.nodes, r.references, r.storage, r.work, stop);
    e.platform = platform;
    out.line = append(e, settings, points, width, 0, {});
    e.owner.publish(out.owner.planes[0], nullptr);
    out.owner.specific = encode_vector_line_archive(out.archive);
    counts(out.archive, out.owner, r);
    if (out.line >= 0)
        out.bounds = record(out.archive.lines, out.line).value.archived_bounds;
    return out;
}
TemporaryPolyline make_source(const Layer& target, const PolylineToolSettings& settings,
                              std::span<const PolylineRawPoint> points, bool metric, Resources& r,
                              std::stop_token stop) {
    return make_source(target, settings, points, metric,
                       make_document(target.common.width, target.common.height, 1, target.common.resolution).base, r,
                       stop);
}
PolylineToolResult line(DocumentData& d, const PolylineToolSettings& settings, std::span<const PolylineRawPoint> points,
                        bool metric, const std::optional<RasterSelection>& selection, std::stop_token stop,
                        const FrozenVectorLineSelection* native_selection,
                        vector_draw_history_detail::DrawingChange* history, StylosInputPlatform platform) {
    poll(stop);
    if (!line_target(d))
        throw std::invalid_argument("PLLN requires ordinary VertLine or pure Line target");
    if (selection)
        throw std::invalid_argument("PLLN selected vector Line needs native replacement binding");
    if (!settings.create_line)
        throw std::invalid_argument("PLLN vector Line entry requires CreateLine");
    const auto& original = d.layers[std::size_t(d.current_layer)];
    const auto& p = *d.active_plane();
    const auto& c = original.common;
    if (original.opaque || p.opaque || p.raster || c.flags[0] || p.common.flags[0] || !c.flags[1] || !p.common.flags[1])
        throw std::invalid_argument("PLLN requires visible unlocked vector Line target");
    if ((c.depth != 32 && c.depth != 64) || c.width <= 0 || c.height <= 0 || c.width > retas::capacity::extent ||
        c.height > retas::capacity::extent || !std::isfinite(d.base.dpi) || d.base.dpi <= 0 ||
        !std::isfinite(c.resolution) || c.resolution <= 0 || p.common.resolution != binary64(c.resolution * 16) ||
        p.common.width || p.common.height || p.common.depth)
        throw std::invalid_argument("PLLN vector Line requires bounded owner and16x child");
    const bool drawing = d.dga && drawing_owner(original);
    const auto profile = drawing ? vector_tool_output_detail::PaintProfile::StylosDrawing
                                 : vector_tool_output_detail::PaintProfile::Normal;
    vector_tool_output_detail::admit_metadata(original, profile);
    Resources r;
    vector_polyline_detail::reserve_document_snapshots(d, r.storage);
    const auto snapshots = r.storage;
    metadata(original, r, drawing, stop);
    const auto edit_reservation = r.storage - snapshots;
    vector_probe_detail::Scope scope;
    if (native_selection) {
        if (native_selection->selection_document_dpi() != d.base.dpi)
            throw std::invalid_argument("PLLN frozen Line selection DPI mismatch");
        scope = vector_line_selection_detail::reserve_line_selection_scope(*native_selection, {c.x, c.y}, r.storage,
                                                                           r.work, stop);
    }
    if (!drawing)
        vector_geometry_detail::validate(original, r.storage, r.work, stop);
    for (const auto& child : original.planes)
        if (child.opaque || child.raster || child.common.resolution != p.common.resolution || child.common.width ||
            child.common.height || child.common.depth ||
            (!vert(child.family) && !pure(child.family) && !paint(child.family)))
            throw std::invalid_argument("PLLN unsupported vector Line sibling");
    const float width = vector_path_raw_half_width(d.base.dpi, settings.pen_width_mm, settings.pen_width_px, metric);
    PolylineToolResult result;
    result.handled = true;
    auto layer = original;
    VectorBounds box;
    VectorBounds replacement;
    std::optional<TemporaryPolyline> temporary;
    Resources source_resources;
    if (scope.configured || pure(p.family)) {
        temporary = make_source(original, settings, points, metric, d.base, r, stop, platform);
        if (temporary->line < 0)
            return result;
        box = temporary->bounds;
        source_resources.wire = r.wire;
        source_resources.nodes = r.nodes;
        source_resources.references = r.references;
    }
    if (vert(p.family)) {
        VectorLineArchive a;
        if (history) {
            history->before.emplace(original);
            charge(r.storage, history->before->retained_bytes(), retas::capacity::bytes,
                   "PLLN retained source exceeds storage");
            charge(r.work, original.specific.size(), retas::capacity::counter, "PLLN source graph copy exceeds work");
            a = history->before->graph();
        } else
            a = decode_vector_line_archive(original);
        counts(a, layer, r);
        {
            auto planes = drawing ? drawing_plane_owners(layer, a, {r.work, stop}, r.storage)
                                  : line_plane_owners(layer, {r.work, stop});
            Editor e(a, nullptr, layer, std::size_t(layer.current_plane), r.wire, r.nodes, r.references, r.storage,
                     r.work, stop, retas::capacity::count);
            if (drawing) {
                e.use_drawing_limits();
                e.platform = platform;
            }
            if (scope.configured) {
                Editor from(temporary->archive, nullptr, temporary->owner, 0, source_resources.wire,
                            source_resources.nodes, source_resources.references, r.storage, r.work, stop);
                from.platform = platform;
                Graph graph(from.a, from.budget);
                if (!graph.line_matches(from.line(temporary->line), scope, false, from.budget))
                    return result;
                const auto copied = vector_eraser_detail::replace_point_pair(from, 0, temporary->line, e,
                                                                             std::size_t(layer.current_plane), scope);
                replacement = copied.replacement_dirty;
            } else {
                const int lc = append(e, settings, points, width, std::size_t(layer.current_plane), planes);
                e.owner.publish(layer.planes[std::size_t(layer.current_plane)], nullptr);
                if (lc < 0)
                    return result;
                box = e.line(lc).archived_bounds;
            }
        }
        const VectorLineArchive* output = &a;
        if (history) {
            history->after.emplace(std::move(a));
            layer.specific = history->after->wire();
            output = &history->after->graph();
            charge(r.work, layer.specific.size(), retas::capacity::counter, "PLLN result wire copy exceeds work");
        } else
            layer.specific = encode_vector_line_archive(a);
        counts(*output, layer, r);
        if (drawing) {
            // The editor and its owner map have retired. Only the final owner
            // and decoded graph accompany the subsequent display projection.
            r.storage -= edit_reservation;
            modal_detail::layer_charge(layer, r.storage);
            charge(r.storage, history ? history->after->retained_bytes() : vector_draw_history_detail::graph_storage(a),
                   retas::capacity::bytes, "PLLN retained drawing output exceeds storage");
        }
        vector_tool_output_detail::admit_output(layer, nullptr, r.storage, r.work, stop, profile,
                                                drawing ? output : nullptr);
        if (history)
            history->work = r.work;
    } else {
        auto a = decode_vector_paint_archive(original);
        if (a.border.common.resolution != p.common.resolution)
            throw std::invalid_argument("PLLN Border DPI mismatch");
        counts(a.base, layer, r, &a);
        vector_fill_detail::validate_paint_owners(a, layer, {r.work, stop});
        Editor e(a.base, &a, layer, BorderOwnerTag{}, r.wire, r.nodes, r.references, r.storage, r.work, stop);
        vector_boundary_detail::Integrator destination(e);
        if (scope.configured) {
            Editor from(temporary->archive, nullptr, temporary->owner, 0, source_resources.wire, source_resources.nodes,
                        source_resources.references, r.storage, r.work, stop);
            const auto copied = vector_line_selection_detail::replace_selected_pure_line(
                from, 0, temporary->line, destination, std::size_t(layer.current_plane), scope);
            replacement = copied.destination_dirty;
        } else {
            vector_line_paint_detail::ConversionSettings options;
            options.planes = {{0, std::size_t(layer.current_plane)}};
            (void)vector_line_paint_detail::convert_line(destination, temporary->archive, temporary->owner,
                                                         temporary->line, options, true);
        }
        store_vector_paint_archive(layer, a);
        counts(a.base, layer, r, &a);
        vector_tool_output_detail::admit_output(layer, &a, r.storage, r.work, stop);
    }
    // CreateFill is dormant on these Line routes: native55CF3D/543230 commit
    // the actual LC material only, never an invented Paint Face.
    result.storage_changed = layer.specific != original.specific ||
                             layer.runtime_vector_high_water != original.runtime_vector_high_water ||
                             !vector_runtime_detail::face_colors_equal(layer, original);
    for (std::size_t i = 0; i < layer.planes.size(); ++i)
        result.storage_changed |= layer.planes[i].specific != original.planes[i].specific;
    result.converter_dirty = replacement;
    if (drawing)
        result.drawing_history = scope.configured ? replacement : box;
    result.performed =
        result.storage_changed &&
        (!scope.configured || (replacement.left < replacement.right && replacement.top < replacement.bottom));
    if (!result.storage_changed)
        return result;
    // 55D252 uses the original source LC cache. Selected543230 and pure
    // 6043B0 history consume separate rects, unlike ordinary604300's inplace
    // history inflation on the source rect.
    result.dirty = damage(box, scope.configured || pure(p.family), drawing);
    poll(stop);
    d.layers[std::size_t(d.current_layer)] = std::move(layer);
    return result;
}
PolylineToolResult paint(DocumentData& d, const PolylineToolSettings& settings,
                         std::span<const PolylineRawPoint> points, bool metric,
                         const std::optional<RasterSelection>& selection, std::stop_token stop,
                         const FrozenVectorToolSelection* native_selection, PolylinePaintMaskOptions mask_options) {
    poll(stop);
    if (selection)
        throw std::invalid_argument("PLLN selected Paint outline needs native replacement binding");
    if (!settings.create_line)
        throw std::invalid_argument("PLLN Paint mask entry requires CreateLine");
    Resources resources;
    vector_polyline_detail::reserve_document_snapshots(d, resources.storage);
    const auto* native = native_selection ? &vector_selection_detail::reserve_vector_tool_selection(
                                                *native_selection, resources.storage, resources.work, stop)
                                          : nullptr;
    if (native && !native->available()) {
        PolylineToolResult result;
        result.handled = true;
        return result;
    }
    auto target = vector_polyline_detail::prepare_paint_target(d, resources.storage, resources.work, stop);
    const auto& original = d.layers[std::size_t(d.current_layer)];
    auto source = make_source(original, settings, points, metric, d.base, resources, stop);
    PolylineToolResult result;
    result.handled = true;
    if (source.line < 0)
        return result;
    // 55C020 uses a real depth1 offscreen at4x owner DPI/dimensions. Its
    // trace clip comes from the ORIGINAL LC cache;62EFA0's extra inflation is
    // a separate drawing channel and never replaces that trace rectangle.
    VectorRenderContext context;
    context.width = original.common.width * 4;
    context.height = original.common.height * 4;
    context.depth = 1;
    context.resolution = binary64(original.common.resolution * 4);
    context.base_scale = binary64(binary64(source.owner.common.resolution / context.resolution) * 16);
    context.oversample = 1;
    const auto edge = [&](int n, int add) {
        return integer(
            std::trunc(binary64(double(n) * binary64(context.resolution / source.owner.planes[0].common.resolution))) +
            add);
    };
    context.clip = VectorBounds{edge(source.bounds.left, -1), edge(source.bounds.top, -1), edge(source.bounds.right, 1),
                                edge(source.bounds.bottom, 1)};
    const auto stored = vector_render_detail::decode_stored_line_planes(source.owner);
    if (stored.size() != 1)
        throw std::invalid_argument("PLLN temporary mask source requires one actual VertLine child");
    auto mask = vector_render_detail::render_stored_line_circle_mask_4x(
        stored[0], context, {mask_options.minimum_width}, {resources.storage, resources.work}, stop);
    resources.storage = mask.costs.storage;
    resources.work = mask.costs.work;
    const Budget budget{resources.work, stop};
    const auto c = mask.trace_clip;
    auto scope = vector_menu_scope_detail::mask(
        mask.mask, {0, 0}, Rect{c.left, c.top, c.right - c.left, c.bottom - c.top}, budget, context.base_scale);
    auto traced = vector_mask_detail::trace(scope, resources.storage, budget,
                                            vector_mask_detail::ContourProfile::PolylineOutline);
    if (traced.graph.models.empty())
        return result;
    Layer scratch_owner;
    scratch_owner.family = 0x21200000;
    scratch_owner.common = original.common;
    scratch_owner.common.resolution = d.base.dpi;
    scratch_owner.current_plane = 0;
    VectorPaintArchive scratch;
    scratch.base = std::move(traced.graph);
    scratch.face_high_water.fill(-1);
    scratch.border.common = original.planes[std::size_t(original.current_plane)].common;
    scratch.border.common.resolution = binary64(d.base.dpi * 16);
    scratch.border.vertices = std::move(traced.vertices);
    scratch.border.models = std::move(traced.models);
    Plane paint_plane, line_plane;
    paint_plane.family = 0x22100001;
    paint_plane.common = scratch.border.common;
    Writer faces;
    for (int i = 0; i < 3; ++i)
        faces.i32(0);
    paint_plane.specific = faces.data;
    line_plane.family = 0x21110001;
    line_plane.common = paint_plane.common;
    Writer line_refs;
    line_refs.i32(int(traced.lines.size()));
    for (int id : traced.lines)
        line_refs.i32(id);
    line_plane.specific = line_refs.data;
    scratch_owner.planes = {paint_plane, line_plane};
    Resources scratch_resources;
    scratch_resources.storage = resources.storage;
    scratch_resources.work = resources.work;
    counts(scratch.base, scratch_owner, scratch_resources, &scratch);
    {
        Editor e(scratch.base, &scratch, scratch_owner, BorderOwnerTag{}, scratch_resources.wire,
                 scratch_resources.nodes, scratch_resources.references, scratch_resources.storage,
                 scratch_resources.work, stop);
        e.owner.lines = traced.lines;
        vector_boundary_detail::Integrator temporary(e);
        if (temporary.create_region() != 0)
            throw std::invalid_argument("PLLN mask scratch exterior identity is not zero");
        std::map<int, std::size_t> planes;
        for (int id : traced.lines)
            planes.emplace(id, 1);
        // 5C9860→5D5720/5C9570 returns selectedRegions.55C020 stamps those
        // first with PenColor. Only then does its Fill branch visit remaining
        // positive Regions whose Face head is still NULL.
        (void)vector_mask_detail::materialize_samples(temporary, traced.lines, planes, 0, settings.pen_color);
        if (settings.create_fill) {
            const auto regions = scratch.border.regions;
            for (int id : regions) {
                const auto& region = record(scratch.regions, id).value;
                if (region.faces.empty() && !region.outer.members.empty())
                    (void)temporary.create_face(0, id, {id, 1, settings.fill_color, -1});
            }
        }
        temporary.publish();
    }
    return vector_polyline_detail::copy_paint_patch(d, target, scratch, scratch_owner, source.bounds,
                                                    scratch_resources.storage, scratch_resources.work, stop, native);
}
}  // namespace retas::vector_polyline_outline_detail
