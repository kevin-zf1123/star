#include "retas/capacity.hpp"
#include "../../vector/geometry/vector_temporary_coordinates.hpp"
#include "../../document/vector_draw_history.hpp"
#include "vector_line_curve_tool.hpp"
#include "../../vector/geometry/vector_curve_math.hpp"
#include "../../vector/edit/vector_line_paint_convert.hpp"
#include "../../vector/edit/vector_fill_boundary.hpp"
#include "../../vector/vector_tool_output_admission.hpp"
#include "../../vector/edit/vector_line_selection.hpp"
#include "vector_eraser_point_trim.hpp"
#include "../../vector/edit/vector_line_selected_copy.hpp"
#include "retas/vector_color_metadata.hpp"
namespace retas::vector_line_curve_detail {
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
        throw std::runtime_error("LINE/CURV vector cancelled");
}
void metadata(const Layer& l, std::uint64_t& storage, std::uint64_t& work, bool drawing, std::stop_token stop = {}) {
    if (l.planes.size() > retas::capacity::count)
        throw std::length_error("LINE/CURV vector sibling limit");
    std::uint64_t wire{}, bytes = sizeof(Layer);
    const auto add = [&](std::uint64_t n) {
        charge(bytes, n, retas::capacity::counter, "LINE/CURV snapshot metadata limit");
    };
    charge(wire, l.specific.size(), retas::capacity::section, "LINE/CURV vector input wire limit");
    add(l.common.name.size() + l.common.suffix.size() + l.suffix.size() + l.plane_suffix.size() +
        l.opaque_record.size());
    for (const auto& p : l.planes) {
        charge(wire, p.specific.size(), retas::capacity::section, "LINE/CURV vector input wire limit");
        add(sizeof(Plane) + p.common.name.size() + p.common.suffix.size() + p.suffix.size() + p.opaque_record.size());
    }
    charge(storage, 4 * bytes + 16 * wire + 4096 * 512, retas::capacity::bytes,
           "LINE/CURV vector staging storage limit");
    charge(work, drawing ? drawing_parse_work(l, stop) : 8 * wire, retas::capacity::counter,
           "LINE/CURV vector parse work limit");
}
struct Counts {
    std::uint64_t wire{}, nodes{}, refs{};
};
Counts counts(const VectorLineArchive& a, const Layer& l, const VectorPaintArchive* p = nullptr) {
    Counts c{l.specific.size(),
             a.vertices.size() + a.scales.size() + a.subcurves.size() + a.models.size() + a.crosspoints.size() +
                 a.lines.size(),
             0};
    for (const auto& v : a.vertices)
        c.refs += v.value.subcurves.size();
    for (const auto& s : a.subcurves)
        c.refs += s.value.scales.size();
    for (const auto& m : a.models) {
        c.refs += m.value.subcurves.size();
        for (int cp : m.value.crosspoints)
            c.refs += cp >= 0;
    }
    for (const auto& lc : a.lines)
        c.refs += lc.value.members.size();
    if (p) {
        c.nodes += p->loops.size() + p->regions.size() + p->faces.size() + p->gradnodes.size() + p->gradations.size() +
                   p->textures.size();
        c.refs += p->border.vertices.size() + p->border.models.size() + p->border.regions.size();
        for (const auto& r : p->regions)
            c.refs += r.value.outer.members.size() + r.value.holes.size() + r.value.faces.size();
        for (const auto& loop : p->loops)
            c.refs += loop.value.members.size();
    }
    for (const auto& plane : l.planes) {
        charge(c.wire, plane.specific.size(), retas::capacity::section, "LINE/CURV vector output wire limit");
        if (vert(plane.family)) {
            auto t = vector_line_plane_topology(plane);
            c.refs += t.vertices.size() + t.models.size() + t.lines.size();
        } else if (pure(plane.family))
            c.refs += vector_line_plane_references(plane).size();
        else if (p && paint(plane.family)) {
            vector_material_detail::PaintLists lists(plane);
            for (const auto& ids : lists.ids)
                c.refs += ids.size();
        }
    }
    return c;
}
VectorLineCurveSeed seed(const LineCurveRawDraft& draft) {
    if (draft.kind != VectorLineCurveKind::Line && draft.kind != VectorLineCurveKind::Quadratic)
        throw std::invalid_argument("Invalid LINE/CURV vector kind");
    auto a = draft.start, e = draft.end;
    const auto r = numeric_detail::binary64;
    const auto point = [](LineCurveRawPoint p) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || std::abs(p.x) > 134217727.0 || std::abs(p.y) > 134217727.0)
            throw std::invalid_argument("LINE/CURV vector point exceeds persistent raw domain");
    };
    point(a);
    point(e);
    // 553970 var20=0: unlike the raster E.x+1 branch, widen both raw ends3.
    if (r(a.x - 1e-8) < e.x && e.x < r(a.x + 1e-8) && r(a.y - 1e-8) < e.y && e.y < r(a.y + 1e-8)) {
        a.x = r(a.x - 3);
        e.x = r(e.x + 3);
        point(a);
        point(e);
    }
    VectorLineCurveSeed out{draft.kind, {std::trunc(a.x), std::trunc(a.y)}, {}, {std::trunc(e.x), std::trunc(e.y)}};
    if (draft.kind == VectorLineCurveKind::Quadratic) {
        point(draft.control);
        out.control = {std::trunc(draft.control.x), std::trunc(draft.control.y)};
    }
    return out;
}
int append(Editor& edit, const VectorLineGeometry& initial, VectorLineCurveKind kind, std::map<int, std::size_t> planes,
           std::size_t plane) {
    const auto& source = initial.archive;
    const auto& sc = source.subcurves.at(0).value;
    const int lc = edit.new_line(source.lines.at(0).value);
    auto mc = source.models.at(0).value;
    mc.subcurves.clear();
    mc.line = lc;
    mc.crosspoints = {-1, -1};
    const int model = edit.create(edit.a.models, 3, mc);
    edit.owner.models.push_back(model);
    edit.reference();
    edit.line(lc).members.push_back({model, 1});
    edit.reference();
    const int a =
        edit.create(edit.a.vertices, 0, VectorVertex{source.vertices.at(0).value.x, source.vertices.at(0).value.y, {}});
    edit.owner.vertices.push_back(a);
    edit.reference();
    const int b =
        edit.create(edit.a.vertices, 0, VectorVertex{source.vertices.at(1).value.x, source.vertices.at(1).value.y, {}});
    edit.owner.vertices.push_back(b);
    edit.reference();
    const int sub = edit.create(edit.a.subcurves, 2, VectorSubcurve{a, b, sc.control_x, sc.control_y, model, {}});
    edit.vertex(a).subcurves.push_back(sub);
    edit.vertex(b).subcurves.push_back(sub);
    edit.model(model).subcurves.push_back(sub);
    edit.reference(3);
    for (int id : sc.scales) {
        const auto& n = source.scales.at(std::size_t(id)).value;
        const int copy = edit.create(edit.a.scales, 1, n);
        edit.sub(sub).scales.push_back(copy);
        edit.reference();
    }
    planes.emplace(lc, plane);
    if (kind == VectorLineCurveKind::Quadratic)
        normalize(edit, lc, planes);
    else
        edit.cache(lc, true);
    return lc;
}
Rect damage(VectorBounds box, bool direct) {
    if (direct) {
        box.left = integer(double(box.left) - 16);
        box.top = integer(double(box.top) - 16);
        box.right = integer(double(box.right) + 16);
        box.bottom = integer(double(box.bottom) + 16);
    }
    // 604300 expands the direct raw box before553970's61F9A0. The temporary
    // branch converts its source box before543C90, so it has no such expansion.
    const int left = box.left / 16, top = box.top / 16;
    const auto right = std::int64_t(box.right / 16) + 1, bottom = std::int64_t(box.bottom / 16) + 1;
    return {left, top, integer(double(right - left)), integer(double(bottom - top))};
}
Layer temporary(const Layer& target) {
    Layer l;
    l.family = 0x20000200;
    l.common = target.common;
    l.current_plane = 0;
    VectorLineArchive a;
    a.high_water.fill(-1);
    l.specific = encode_vector_line_archive(a);
    Plane p;
    p.family = 0x21210001;
    p.common = target.common;
    p.common.resolution = numeric_detail::binary64(p.common.resolution * 16);
    p.common.width = p.common.height = p.common.depth = 0;
    Writer t, lc, w;
    t.i32(0);
    t.i32(0);
    lc.i32(0);
    w.section(t.data);
    w.section(lc.data);
    p.specific = w.data;
    l.planes = {p};
    return l;
}
}  // namespace
bool target(const DocumentData& d) noexcept {
    if (d.current_layer < 0 || d.current_layer >= int(d.layers.size()) || !d.active_plane())
        return false;
    const auto& l = d.layers[std::size_t(d.current_layer)];
    const auto f = d.active_plane()->family;
    return ((l.family == 0x22100000 || l.family == 0x24400000) && vert(f)) ||
           ((l.family == 0x21200000 || l.family == 0x20800000) && pure(f));
}
// 60D670 serializes+20/+28/+2C as flags0/1/2;552640 tests+20/+28.
// The marked(+2C) field is not this command's admission gate.
bool ready(const DocumentData& d) noexcept {
    if (!target(d))
        return false;
    const auto& l = d.layers[std::size_t(d.current_layer)];
    const auto& p = *d.active_plane();
    return !l.opaque && !p.opaque && !p.raster && !l.common.flags[0] && !p.common.flags[0] && l.common.flags[1] &&
           p.common.flags[1];
}
void admit_capture(const DocumentData& d, const FrozenVectorLineSelection* selection) {
    if (!target(d))
        return;
    std::uint64_t storage{}, work{};
    const auto& owner = d.layers[std::size_t(d.current_layer)];
    const bool drawing = d.dga && drawing_owner(owner);
    metadata(owner, storage, work, drawing);
    vector_tool_output_detail::admit_metadata(owner, drawing ? vector_tool_output_detail::PaintProfile::StylosDrawing
                                                             : vector_tool_output_detail::PaintProfile::Normal);
    std::uint64_t bytes = sizeof(DocumentData);
    const auto add = [&](std::uint64_t n) {
        charge(bytes, n, retas::capacity::counter, "LINE/CURV document capture metadata limit");
    };
    add(d.base.suffix.size() + d.preview.size() + d.layer_suffix.size() + d.trailing.size());
    for (const auto& l : d.layers) {
        add(sizeof(Layer) + l.common.name.size() + l.common.suffix.size() + l.specific.size() + l.suffix.size() +
            l.plane_suffix.size() + l.opaque_record.size());
        for (const auto& p : l.planes)
            add(sizeof(Plane) + p.common.name.size() + p.common.suffix.size() + p.specific.size() + p.suffix.size() +
                p.opaque_record.size() + (p.raster ? p.raster->tiles.size() * 128 : 0));
    }
    // Live data, captured data, prepared data and transact's rollback snapshot.
    charge(storage, 4 * bytes, retas::capacity::bytes, "LINE/CURV document capture storage limit");
    if (selection) {
        if (selection->selection_document_dpi() != d.base.dpi)
            throw std::invalid_argument("LINE/CURV selection document DPI differs from target");
        const auto& c = d.layers[std::size_t(d.current_layer)].common;
        (void)vector_line_selection_detail::reserve_line_selection_scope(*selection, {c.x, c.y}, storage, work);
    }
}
static LineCurveToolResult apply_bound(DocumentData& d, const LineCurveRawDraft& draft,
                                       const VectorLineCurveMaterial& material,
                                       const std::optional<RasterSelection>& selection,
                                       const FrozenVectorLineSelection* indication, std::stop_token stop,
                                       vector_draw_history_detail::DrawingChange* history) {
    poll(stop);
    if (!ready(d))
        throw std::invalid_argument("LINE/CURV requires visible unlocked native vector target");
    if (selection)
        throw std::invalid_argument("LINE/CURV vector selection requires its native selected-area geometry adapter");
    const auto& original = d.layers[std::size_t(d.current_layer)];
    const auto& c = original.common;
    const auto& p = *d.active_plane();
    const bool drawing = d.dga && drawing_owner(original);
    const auto profile = drawing ? vector_tool_output_detail::PaintProfile::StylosDrawing
                                 : vector_tool_output_detail::PaintProfile::Normal;
    vector_tool_output_detail::admit_metadata(original, profile);
    if ((c.depth != 32 && c.depth != 64) || c.width <= 0 || c.height <= 0 || c.width > retas::capacity::extent ||
        c.height > retas::capacity::extent || !std::isfinite(d.base.dpi) || d.base.dpi <= 0 ||
        !std::isfinite(c.resolution) || c.resolution <= 0 ||
        p.common.resolution != numeric_detail::binary64(c.resolution * 16) || p.common.width || p.common.height ||
        p.common.depth)
        throw std::invalid_argument("LINE/CURV vector requires bounded native16x32/64 owner and16x child");
    std::uint64_t storage{}, work{};
    metadata(original, storage, work, drawing, stop);
    Budget budget{work, stop};
    budget.charge();
    std::optional<vector_probe_detail::Scope> scope;
    if (indication) {
        if (indication->selection_document_dpi() != d.base.dpi)
            throw std::invalid_argument("LINE/CURV selection document DPI differs from target");
        scope =
            vector_line_selection_detail::reserve_line_selection_scope(*indication, {c.x, c.y}, storage, work, stop);
    }
    if (!drawing)
        vector_geometry_detail::validate(original, storage, work, stop);
    for (const auto& sibling : original.planes)
        if (sibling.common.resolution != p.common.resolution || sibling.common.width || sibling.common.height ||
            sibling.common.depth || sibling.opaque || sibling.raster ||
            (!vert(sibling.family) && !pure(sibling.family) && !paint(sibling.family)))
            throw std::invalid_argument("LINE/CURV vector unsupported sibling metadata");
    const auto initial = vector_curve_detail::build_line_curve_initial_seed(seed(draft), material, work, stop);
    const auto& input = initial.archive;
    const auto initial_nodes =
        input.vertices.size() + input.scales.size() + input.subcurves.size() + input.models.size() + input.lines.size();
    charge(storage, initial_nodes * 512, retas::capacity::bytes, "LINE/CURV vector seed storage limit");
    budget.charge(128 * initial_nodes);
    LineCurveToolResult result;
    result.handled = true;
    Layer layer;
    VectorBounds source_box;
    std::optional<VectorBounds> selected_history;
    const auto load_drawing = [&] {
        if (!history)
            return decode_vector_line_archive(original);
        history->before.emplace(original);
        charge(storage, history->before->retained_bytes(), retas::capacity::bytes,
               "LINE/CURV retained source exceeds storage");
        budget.charge(original.specific.size());
        return VectorLineArchive(history->before->graph());
    };
    const auto finish_drawing = [&](VectorLineArchive& graph) {
        const VectorLineArchive* output = &graph;
        if (history) {
            history->after.emplace(std::move(graph));
            layer.specific = history->after->wire();
            output = &history->after->graph();
            budget.charge(layer.specific.size());
        } else
            layer.specific = encode_vector_line_archive(graph);
        (void)counts(*output, layer);
        vector_tool_output_detail::admit_output(layer, nullptr, storage, work, stop, profile,
                                                drawing ? output : nullptr);
        if (history)
            history->work = work;
    };
    if (vert(p.family) && scope && scope->configured) {
        auto a = load_drawing();
        auto n = counts(a, original);
        layer = original;
        if (drawing)
            (void)drawing_plane_owners(original, a, budget, storage);
        auto input_layer = temporary(original);
        vector_temporary_detail::retag(input_layer, original.common, d.base);
        auto input_archive = decode_vector_line_archive(input_layer);
        auto in = counts(input_archive, input_layer);
        Editor source(input_archive, nullptr, input_layer, 0, in.wire, in.nodes, in.refs, storage, work, stop);
        source.platform = material.input_platform;
        const int lc = append(source, initial, draft.kind, {}, 0);
        const auto live = std::ranges::find(input_archive.lines, lc, &VectorPoolRecord<VectorLine>::index);
        if (live == input_archive.lines.end() || live->value.members.empty())
            return result;
        source_box = live->value.archived_bounds;
        result.dirty = damage(source_box, false);
        Graph graph(input_archive, budget);
        if (!graph.line_matches(live->value, *scope, false, budget))
            return result;
        Editor destination(a, nullptr, layer, std::size_t(layer.current_plane), n.wire, n.nodes, n.refs, storage, work,
                           stop, retas::capacity::count);
        if (drawing) {
            destination.use_drawing_limits();
            destination.platform = material.input_platform;
        }
        const auto copy = vector_eraser_detail::replace_point_pair(source, 0, lc, destination,
                                                                   std::size_t(layer.current_plane), *scope, false);
        if (drawing)
            selected_history = copy.replacement_dirty;
        finish_drawing(a);
    } else if (vert(p.family)) {
        auto a = load_drawing();
        auto n = counts(a, original);
        auto planes =
            drawing ? drawing_plane_owners(original, a, budget, storage) : line_plane_owners(original, budget);
        layer = original;
        Editor e(a, nullptr, layer, std::size_t(layer.current_plane), n.wire, n.nodes, n.refs, storage, work, stop,
                 retas::capacity::count);
        if (drawing) {
            e.use_drawing_limits();
            e.platform = material.input_platform;
        }
        const int lc = append(e, initial, draft.kind, planes, std::size_t(layer.current_plane));
        e.owner.publish(layer.planes[std::size_t(layer.current_plane)], nullptr);
        const auto live = std::ranges::find(a.lines, lc, &VectorPoolRecord<VectorLine>::index);
        if (live == a.lines.end())
            return result;
        source_box = live->value.archived_bounds;
        result.dirty = damage(source_box, true);
        finish_drawing(a);
    } else {
        auto target = decode_vector_paint_archive(original);
        if (target.border.common.resolution != p.common.resolution)
            throw std::invalid_argument("LINE/CURV Paint Border DPI mismatch");
        auto n = counts(target.base, original, &target);
        vector_fill_detail::validate_paint_owners(target, original, budget);
        layer = original;
        auto input_layer = temporary(original);
        vector_temporary_detail::retag(input_layer, original.common, d.base);
        auto a = decode_vector_line_archive(input_layer);
        auto in = counts(a, input_layer);
        Editor source(a, nullptr, input_layer, 0, in.wire, in.nodes, in.refs, storage, work, stop);
        const int lc = append(source, initial, draft.kind, {}, 0);
        source.owner.publish(input_layer.planes[0], nullptr);
        const auto live = std::ranges::find(a.lines, lc, &VectorPoolRecord<VectorLine>::index);
        if (live == a.lines.end() || live->value.members.empty())
            return result;
        source_box = live->value.archived_bounds;
        Editor e(target.base, &target, layer, BorderOwnerTag{}, n.wire, n.nodes, n.refs, storage, work, stop);
        vector_boundary_detail::Integrator convert(e);
        vector_line_paint_detail::ConversionSettings options;
        options.planes = {{0, std::size_t(original.current_plane)}};
        if (scope && scope->configured)
            (void)vector_line_selection_detail::replace_selected_pure_line(source, 0, lc, convert,
                                                                           std::size_t(original.current_plane), *scope);
        else {
            input_layer.specific = encode_vector_line_archive(a);
            (void)vector_line_paint_detail::convert_line(convert, a, input_layer, lc, options, true);
        }
        store_vector_paint_archive(layer, target);
        (void)counts(target.base, layer, &target);
        result.dirty = damage(source_box, false);
        vector_tool_output_detail::admit_output(layer, &target, storage, work, stop);
    }
    result.history_context = selected_history.value_or(source_box);
    result.performed = layer.specific != original.specific;
    for (std::size_t i = 0; i < layer.planes.size(); ++i)
        result.performed |= layer.planes[i].specific != original.planes[i].specific;
    if (!result.performed)
        return result;
    budget.charge();
    poll(stop);
    d.layers[std::size_t(d.current_layer)] = std::move(layer);
    return result;
}
LineCurveToolResult apply(DocumentData& d, const LineCurveRawDraft& draft, const VectorLineCurveMaterial& material,
                          const std::optional<RasterSelection>& selection, std::stop_token stop,
                          vector_draw_history_detail::DrawingChange* history) {
    return apply_bound(d, draft, material, selection, nullptr, stop, history);
}
LineCurveToolResult apply_selected(DocumentData& d, const LineCurveRawDraft& draft,
                                   const VectorLineCurveMaterial& material, const FrozenVectorLineSelection& selection,
                                   std::stop_token stop, vector_draw_history_detail::DrawingChange* history) {
    return apply_bound(d, draft, material, {}, &selection, stop, history);
}
}  // namespace retas::vector_line_curve_detail
