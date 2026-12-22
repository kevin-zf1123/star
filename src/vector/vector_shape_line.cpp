#include "retas/capacity.hpp"
#include "geometry/vector_temporary_coordinates.hpp"
#include "vector_shape_line.hpp"
#include "vector_shape_paint.hpp"
#include "vector_tool_output_admission.hpp"
#include "edit/vector_line_paint_convert.hpp"
#include "edit/vector_fill_boundary.hpp"
#include "edit/vector_line_selection.hpp"
#include "edit/vector_line_selected_copy.hpp"
#include "retas/vector_path_builder.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../document/vector_draw_history.hpp"
#include "../document/modal_document_guard.hpp"
#include <bit>

namespace retas::vector_shape_line_detail {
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
        throw std::runtime_error("SHAP vector Line cancelled");
}
struct Resources {
    std::uint64_t wire{}, nodes{}, refs{}, storage{}, work{};
};
void metadata(const Layer& l, Resources& r, bool drawing, std::stop_token stop = {}) {
    if (l.planes.size() > retas::capacity::count)
        throw std::length_error("SHAP vector sibling limit");
    std::uint64_t wire{}, bytes = sizeof(Layer) + l.common.name.size() + l.common.suffix.size() + l.suffix.size() +
                                  l.plane_suffix.size() + l.opaque_record.size();
    charge(wire, l.specific.size(), retas::capacity::section, "SHAP vector input wire limit");
    for (const auto& p : l.planes) {
        charge(wire, p.specific.size(), retas::capacity::section, "SHAP vector input wire limit");
        charge(bytes,
               sizeof(Plane) + p.common.name.size() + p.common.suffix.size() + p.suffix.size() + p.opaque_record.size(),
               retas::capacity::counter, "SHAP vector metadata limit");
    }
    if (bytes > retas::capacity::bytes)
        throw std::length_error("SHAP vector metadata limit");
    charge(r.storage, 4 * bytes + 16 * wire + 4096 * 512, retas::capacity::bytes, "SHAP vector staging storage limit");
    charge(r.work, drawing ? drawing_parse_work(l, stop) : 8 * wire, retas::capacity::counter,
           "SHAP vector parse work limit");
}
void counts(const VectorLineArchive& a, const Layer& l, Resources& r, const VectorPaintArchive* p = nullptr) {
    r.wire = l.specific.size();
    r.nodes = a.vertices.size() + a.scales.size() + a.subcurves.size() + a.models.size() + a.crosspoints.size() +
              a.lines.size();
    r.refs = 0;
    for (const auto& v : a.vertices)
        r.refs += v.value.subcurves.size();
    for (const auto& s : a.subcurves)
        r.refs += s.value.scales.size();
    for (const auto& m : a.models) {
        r.refs += m.value.subcurves.size();
        for (int cp : m.value.crosspoints)
            r.refs += cp >= 0;
    }
    for (const auto& lc : a.lines)
        r.refs += lc.value.members.size();
    if (p) {
        r.nodes += p->loops.size() + p->regions.size() + p->faces.size() + p->gradnodes.size() + p->gradations.size() +
                   p->textures.size();
        r.refs += p->border.vertices.size() + p->border.models.size() + p->border.regions.size();
        for (const auto& region : p->regions)
            r.refs += region.value.outer.members.size() + region.value.holes.size() + region.value.faces.size();
        for (const auto& loop : p->loops)
            r.refs += loop.value.members.size();
    }
    for (const auto& child : l.planes) {
        charge(r.wire, child.specific.size(), retas::capacity::section, "SHAP vector wire limit");
        if (vert(child.family)) {
            const auto t = vector_line_plane_topology(child);
            r.refs += t.vertices.size() + t.models.size() + t.lines.size();
        } else if (pure(child.family))
            r.refs += vector_line_plane_references(child).size();
        else if (p && paint(child.family)) {
            vector_material_detail::PaintLists lists(child);
            for (const auto& ids : lists.ids)
                r.refs += ids.size();
        }
    }
    if (r.wire > retas::capacity::section)
        throw std::length_error("SHAP vector graph budget exceeded");
}
VectorFaceGeometry primitive(const ShapeToolSettings& s, ShapeGeometryPacket packet, double dpi, std::stop_token stop) {
    auto fill = s;
    fill.create_line = 0;
    fill.create_fill = 1;
    fill.fill_color = s.pen_color;
    return shape_fill_geometry(fill, packet, dpi, stop);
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
int append(Editor& e, const ShapeToolSettings& settings, const VectorFaceGeometry& geometry, ShapeGeometryPacket packet,
           float width, double dpi, bool metric, std::size_t plane, std::map<int, std::size_t> planes) {
    std::uint64_t spans{};
    for (const auto& m : geometry.models)
        spans += m.spans.size();
    if (geometry.vertices.size() + geometry.models.size() + spans + 1 +
            (settings.shape_type == 1 ? 0 : 2 * geometry.models.size()) >
        retas::capacity::count)
        throw std::length_error("SHAP persistent primitive record limit");
    VectorLine style;
    style.half_width_bits = std::bit_cast<std::uint32_t>(width);
    style.color = settings.pen_color;
    const int lc = e.new_line(style);
    planes.emplace(lc, plane);
    // 5603E0 creates LC first;5CE0C0/5CE3F0/5CE6D0 then allocate ALL
    // primitive Vertices followed by one duplicate first Vertex for VertLine.
    // MC/SC identities subsequently come from the persistent pools, not the
    // dense geometry carrier. Direct ordinary VertLine retains this seam.
    std::vector<int> vertices;
    for (const auto& p : geometry.vertices) {
        e.budget.charge();
        if (std::abs(std::int64_t(p.x)) > 134217727 || std::abs(std::int64_t(p.y)) > 134217727)
            throw std::invalid_argument("SHAP persistent point exceeds native endpoint domain");
        const int id = e.create(e.a.vertices, 0, VectorVertex{p.x, p.y, {}});
        vertices.push_back(id);
        e.owner.vertices.push_back(id);
        e.reference();
    }
    const auto first = geometry.vertices.front();
    const int duplicate = e.create(e.a.vertices, 0, VectorVertex{first.x, first.y, {}});
    e.owner.vertices.push_back(duplicate);
    e.reference();
    for (const auto& input : geometry.models) {
        VectorModelCurve model;
        model.flags = settings.shape_type == 1 ? 2 : 15;
        model.line = lc;
        model.targets = {-1, -1};
        model.crosspoints = {-1, -1};
        const int mc = e.create(e.a.models, 3, model);
        e.owner.models.push_back(mc);
        e.reference();
        for (const auto& span : input.spans) {
            e.budget.charge();
            if (span.start >= vertices.size() || span.end >= vertices.size() ||
                std::abs(std::int64_t(span.control_x)) > 134217727 ||
                std::abs(std::int64_t(span.control_y)) > 134217727)
                throw std::invalid_argument("SHAP persistent span exceeds native domain");
            const int start = vertices[span.start], end = span.end ? vertices[span.end] : duplicate;
            const int sc =
                e.create(e.a.subcurves, 2, VectorSubcurve{start, end, span.control_x, span.control_y, mc, {}});
            e.model(mc).subcurves.push_back(sc);
            e.vertex(start).subcurves.push_back(sc);
            e.vertex(end).subcurves.push_back(sc);
            e.reference(3);
        }
        e.line(lc).members.push_back({mc, 1});
        e.reference();
    }
    if (settings.shape_type != 1) {
        // The linear primitive leaves execute5B7D70, then5B4470; the
        // ellipse primitive deliberately only performs59B840(1).
        vector_edit_detail::rebuild_line_endpoints(e.a, e.layer, lc, planes, e.wire, e.nodes, e.refs, e.storage,
                                                   e.budget.work, e.budget.stop, e.indexed_lookup ? &e : nullptr);
        e.slots[4].reset();
        charge(e.storage, geometry.vertices.size() * 1536, retas::capacity::bytes,
               "SHAP seam preparation storage limit");
        e.budget.charge(geometry.vertices.size() * 512);
        const auto seam = shape_outline_contour(settings, packet, dpi, metric, e.budget.stop);
        if (seam.profiles.empty() || !seam.profiles.front().start || !seam.profiles.back().end)
            throw std::invalid_argument("SHAP linear primitive missing recovered seam");
        const auto apply = [&](int mc, int lane, const VectorEndpointProfile& p) {
            int id = e.model(mc).crosspoints[std::size_t(lane)];
            if (id < 0) {
                id = e.create(e.a.crosspoints, 4, descriptor(p));
                e.model(mc).crosspoints[std::size_t(lane)] = id;
                e.reference();
            } else
                e.value(e.a.crosspoints, id) = descriptor(p);
            e.model(mc).flags |= lane ? 0x20u : 0x10u;
        };
        apply(e.line(lc).members.front().model, 0, *seam.profiles.front().start);
        apply(e.line(lc).members.back().model, 1, *seam.profiles.back().end);
    }
    e.cache(lc, true);
    return lc;
}
Rect damage(VectorBounds box, int raw_padding = 0) {
    if (box.left >= box.right || box.top >= box.bottom)
        return {};
    const auto low = [&](int value) { return int((std::int64_t(value) - raw_padding) / 16); };
    const auto high = [&](int value) { return int((std::int64_t(value) + raw_padding) / 16) + 1; };
    const int x = low(box.left), y = low(box.top);
    return {x, y, high(box.right) - x, high(box.bottom) - y};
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
void mode_gate(const ShapeToolSettings& settings) {
    if (settings.create_fill || !settings.create_line)
        throw std::invalid_argument("SHAP Line slice requires CreateLine; native CreateFill mode excludes this target");
}
void preview(const ShapeToolSettings& s, ShapeGeometryPacket packet, double dpi, bool metric, std::stop_token stop) {
    mode_gate(s);
    (void)vector_path_raw_half_width(dpi, s.pen_width_mm, s.pen_width_px, metric);
    (void)primitive(s, packet, dpi, stop);
    if (s.shape_type != 1)
        (void)shape_outline_contour(s, packet, dpi, metric, stop);
}
std::uint64_t admit_capture(const DocumentData& d, const FrozenVectorLineSelection* selection,
                            std::uint64_t witness_storage, std::uint64_t witness_work) {
    if (!line_target(d))
        throw std::invalid_argument("SHAP raster Scope requires vector Line target");
    const auto& owner = d.layers[std::size_t(d.current_layer)];
    const bool drawing = d.dga && drawing_owner(owner);
    vector_tool_output_detail::admit_metadata(owner, drawing ? vector_tool_output_detail::PaintProfile::StylosDrawing
                                                             : vector_tool_output_detail::PaintProfile::Normal);
    Resources r;
    r.storage = witness_storage;
    r.work = witness_work;
    metadata(owner, r, drawing);
    vector_shape_detail::reserve_document_snapshots(d, r.storage);
    const auto before_selection = r.storage;
    if (selection) {
        if (selection->selection_document_dpi() != d.base.dpi)
            throw std::invalid_argument("SHAP Line selection document DPI differs from target");
        (void)vector_line_selection_detail::reserve_line_selection_scope(*selection, {owner.common.x, owner.common.y},
                                                                         r.storage, r.work);
    }
    return r.storage - before_selection;
}
ShapeToolResult line(DocumentData& d, const ShapeToolSettings& s, ShapeGeometryPacket packet, bool metric,
                     std::stop_token stop, const FrozenVectorLineSelection* selection, std::uint64_t witness_storage,
                     std::uint64_t witness_work, vector_draw_history_detail::DrawingChange* history) {
    mode_gate(s);
    poll(stop);
    if (!line_target(d))
        throw std::invalid_argument("SHAP requires ordinary VertLine or pure Line target");
    const auto& original = d.layers[std::size_t(d.current_layer)];
    const auto& p = *d.active_plane();
    const auto& c = original.common;
    if (original.opaque || p.opaque || p.raster || c.flags[0] || p.common.flags[0] || !c.flags[1] || !p.common.flags[1])
        throw std::invalid_argument("SHAP requires visible unlocked vector Line target");
    if ((c.depth != 32 && c.depth != 64) || c.width <= 0 || c.height <= 0 || c.width > retas::capacity::extent ||
        c.height > retas::capacity::extent || !std::isfinite(d.base.dpi) || d.base.dpi <= 0 ||
        !std::isfinite(c.resolution) || c.resolution <= 0 || p.common.resolution != binary64(c.resolution * 16) ||
        p.common.width || p.common.height || p.common.depth)
        throw std::invalid_argument("SHAP vector Line requires bounded owner and16x child");
    const bool drawing = d.dga && drawing_owner(original);
    const auto profile = drawing ? vector_tool_output_detail::PaintProfile::StylosDrawing
                                 : vector_tool_output_detail::PaintProfile::Normal;
    vector_tool_output_detail::admit_metadata(original, profile);
    Resources r;
    r.storage = witness_storage;
    r.work = witness_work;
    vector_shape_detail::reserve_document_snapshots(d, r.storage);
    const auto snapshots = r.storage;
    metadata(original, r, drawing, stop);
    const auto edit_reservation = r.storage - snapshots;
    if (selection && selection->selection_document_dpi() != d.base.dpi)
        throw std::invalid_argument("SHAP Line selection document DPI differs from target");
    std::optional<vector_probe_detail::Scope> scope;
    if (selection)
        scope =
            vector_line_selection_detail::reserve_line_selection_scope(*selection, {c.x, c.y}, r.storage, r.work, stop);
    if (!drawing)
        vector_geometry_detail::validate(original, r.storage, r.work, stop);
    for (const auto& child : original.planes)
        if (child.opaque || child.raster || child.common.resolution != p.common.resolution || child.common.width ||
            child.common.height || child.common.depth ||
            (!vert(child.family) && !pure(child.family) && !paint(child.family)))
            throw std::invalid_argument("SHAP unsupported vector Line sibling");
    const float width = vector_path_raw_half_width(d.base.dpi, s.pen_width_mm, s.pen_width_px, metric);
    const auto geometry = primitive(s, packet, d.base.dpi, stop);
    auto layer = original;
    ShapeToolResult result;
    result.handled = true;
    VectorBounds box;
    if (vert(p.family)) {
        VectorLineArchive archive;
        if (history) {
            history->before.emplace(original);
            charge(r.storage, history->before->retained_bytes(), retas::capacity::bytes,
                   "SHAP drawing source exceeds storage");
            charge(r.work, original.specific.size(), retas::capacity::counter, "SHAP source graph copy exceeds work");
            archive = history->before->graph();
        } else
            archive = decode_vector_line_archive(original);
        counts(archive, layer, r);
        {
            auto owners = drawing ? drawing_plane_owners(layer, archive, {r.work, stop}, r.storage)
                                  : line_plane_owners(layer, {r.work, stop});
            const auto plane = std::size_t(layer.current_plane);
            Editor target(archive, nullptr, layer, plane, r.wire, r.nodes, r.refs, r.storage, r.work, stop,
                          retas::capacity::count);
            if (drawing)
                target.use_drawing_limits();
            if (scope && scope->configured) {
                // Native 541250 makes a temporary VertLine. 543230 uses its
                // raster Scope to copy the selected runs to the real child.
                auto source = factory(original);
                vector_temporary_detail::retag(source, original.common, d.base);
                VectorLineArchive scratch;
                scratch.high_water.fill(-1);
                source.specific = encode_vector_line_archive(scratch);
                Resources temp;
                counts(scratch, source, temp);
                Editor from(scratch, nullptr, source, 0, temp.wire, temp.nodes, temp.refs, r.storage, r.work, stop);
                const int lc = append(from, s, geometry, packet, width, d.base.dpi, metric, 0, {});
                box = from.line(lc).archived_bounds;
                Graph graph(scratch, from.budget);
                if (!graph.line_matches(from.line(lc), *scope, false, from.budget)) {
                    result.dirty = damage(box);
                    poll(stop);
                    return result;
                }
                result.converter_dirty =
                    vector_eraser_detail::replace_point_pair(from, 0, lc, target, plane, *scope, false)
                        .replacement_dirty;
            } else {
                const int lc = append(target, s, geometry, packet, width, d.base.dpi, metric, plane, std::move(owners));
                box = target.line(lc).archived_bounds;
                target.owner.publish(layer.planes[plane], nullptr);
            }
        }
        const VectorLineArchive* output = &archive;
        if (history) {
            history->after.emplace(std::move(archive));
            layer.specific = history->after->wire();
            output = &history->after->graph();
            charge(r.work, layer.specific.size(), retas::capacity::counter, "SHAP result wire copy exceeds work");
        } else
            layer.specific = encode_vector_line_archive(archive);
        counts(*output, layer, r);
        if (drawing) {
            r.storage -= edit_reservation;
            modal_detail::layer_charge(layer, r.storage);
            charge(r.storage,
                   history ? history->after->retained_bytes() : vector_draw_history_detail::graph_storage(archive),
                   retas::capacity::bytes, "SHAP retained output exceeds storage");
        }
        vector_tool_output_detail::admit_output(layer, nullptr, r.storage, r.work, stop, profile,
                                                drawing ? output : nullptr);
        if (history)
            history->work = r.work;
        if (drawing)
            result.drawing_history = scope && scope->configured ? result.converter_dirty : box;
    } else {
        auto source = factory(original);
        vector_temporary_detail::retag(source, original.common, d.base);
        VectorLineArchive archive;
        archive.high_water.fill(-1);
        source.specific = encode_vector_line_archive(archive);
        Resources temporary;
        counts(archive, source, temporary);
        Editor e(archive, nullptr, source, 0, temporary.wire, temporary.nodes, temporary.refs, r.storage, r.work, stop);
        const int lc = append(e, s, geometry, packet, width, d.base.dpi, metric, 0, {});
        box = e.line(lc).archived_bounds;
        e.owner.publish(source.planes[0], nullptr);
        auto a = decode_vector_paint_archive(original);
        if (a.border.common.resolution != p.common.resolution)
            throw std::invalid_argument("SHAP Border DPI mismatch");
        counts(a.base, layer, r, &a);
        vector_fill_detail::validate_paint_owners(a, layer, {r.work, stop});
        Editor target(a.base, &a, layer, BorderOwnerTag{}, r.wire, r.nodes, r.refs, r.storage, r.work, stop);
        vector_boundary_detail::Integrator destination(target);
        if (scope && scope->configured) {
            const auto copied = vector_line_selection_detail::replace_selected_pure_line(
                e, 0, lc, destination, std::size_t(layer.current_plane), *scope);
            result.converter_dirty = copied.destination_dirty;
        } else {
            source.specific = encode_vector_line_archive(archive);
            vector_line_paint_detail::ConversionSettings options;
            options.planes = {{0, std::size_t(layer.current_plane)}};
            (void)vector_line_paint_detail::convert_line(destination, archive, source, lc, options, true);
        }
        store_vector_paint_archive(layer, a);
        counts(a.base, layer, r, &a);
        vector_tool_output_detail::admit_output(layer, &a, r.storage, r.work, stop);
    }
    result.performed = layer.specific != original.specific;
    for (std::size_t i = 0; i < layer.planes.size(); ++i)
        result.performed |= layer.planes[i].specific != original.planes[i].specific;
    result.storage_changed = result.performed;
    result.dirty = damage(box, drawing && !(scope && scope->configured) ? 16 : 0);
    poll(stop);
    d.layers[std::size_t(d.current_layer)] = std::move(layer);
    return result;
}
}  // namespace retas::vector_shape_line_detail
