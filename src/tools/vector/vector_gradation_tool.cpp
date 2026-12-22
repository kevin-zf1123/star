#include "vector_gradation_tool.hpp"
#include "../../vector/vector_shape_gradation.hpp"
#include "../../vector/vector_polyline_paint.hpp"
#include "../../vector/vector_tool_output_admission.hpp"
#include <bit>
#include <cmath>

namespace retas::vector_gradation_detail {
namespace {
using vector_graph_detail::Editor;
using vector_boundary_detail::Integrator;
using vector_probe_detail::Budget;
using vector_material_detail::poll;
using vector_material_detail::charge;
bool positive(VectorBounds b) {
    return b.left < b.right && b.top < b.bottom;
}
bool same_length(const Length& a, const Length& b) {
    return a.unit == b.unit && std::bit_cast<std::uint64_t>(a.value) == std::bit_cast<std::uint64_t>(b.value) &&
           std::bit_cast<std::uint64_t>(a.reference) == std::bit_cast<std::uint64_t>(b.reference);
}
bool common(const CommonElement& a, const CommonElement& b) {
    return a.width == b.width && a.height == b.height && a.depth == b.depth && a.resolution == b.resolution &&
           a.name == b.name && a.flags == b.flags && a.color == b.color && a.x == b.x && a.y == b.y &&
           same_length(a.position[0], b.position[0]) && same_length(a.position[1], b.position[1]) &&
           a.opacity == b.opacity && a.opacity_mode == b.opacity_mode && a.field_14 == b.field_14 &&
           a.suffix == b.suffix;
}
Rect pixel_rect(VectorBounds box) {
    if (!positive(box))
        return {};
    // 5F43B5 __ftol2: lower trunc(raw/16); upper1-trunc(-raw/16).
    const auto l = std::int64_t(box.left) / 16, t = std::int64_t(box.top) / 16;
    const auto r = 1 + std::int64_t(box.right) / 16, b = 1 + std::int64_t(box.bottom) / 16;
    return {vector_graph_detail::integer(double(l)), vector_graph_detail::integer(double(t)),
            vector_graph_detail::integer(double(r - l)), vector_graph_detail::integer(double(b - t))};
}
Rect history_rect(VectorBounds box) {
    if (!positive(box))
        return {};
    // 450C30 proves raw16 inflation only. The public integer Rect is a
    // conservative modern floor/ceil projection, not native replay geometry.
    const auto floor16 = [](std::int64_t n) { return n >= 0 ? n / 16 : -((-n + 15) / 16); };
    const auto ceil16 = [&](std::int64_t n) { return -floor16(-n); };
    const auto l = floor16(std::int64_t(box.left) - 16), t = floor16(std::int64_t(box.top) - 16),
               r = ceil16(std::int64_t(box.right) + 16), b = ceil16(std::int64_t(box.bottom) + 16);
    return {vector_graph_detail::integer(double(l)), vector_graph_detail::integer(double(t)),
            vector_graph_detail::integer(double(r - l)), vector_graph_detail::integer(double(b - t))};
}
}  // namespace
bool target(const DocumentData& d) noexcept {
    if (vector_shape_gradation_detail::target(d))
        return true;
    const auto* p = d.active_plane();
    if (!p || d.current_layer < 0 || std::size_t(d.current_layer) >= d.layers.size())
        return false;
    const auto& l = d.layers[std::size_t(d.current_layer)];
    // 58ADE0 gates the current Paint child and owner visibility/runtime +1C,
    // not owner family or either serialized +2C marked lane. Select62C380's
    // Paint child retains its real owner;5F3430 uses that owner's Border/pools.
    return !l.opaque && (l.family == 0x21200000 || l.family == 0x20800000) && !p->opaque &&
           (p->family == 0x22100001 || p->family == 0x22100002) && !p->raster && !l.common.flags[0] &&
           l.common.flags[1] && !p->common.flags[0] && p->common.flags[1];
}
void admit_capture(const DocumentData& d, const FrozenVectorToolSelection* packet) {
    if (vector_shape_gradation_detail::target(d)) {
        if (packet)
            throw std::invalid_argument("Shape GRAD does not consume a spatial selection packet");
        vector_shape_gradation_detail::admit_capture(d);
        return;
    }
    if (!target(d))
        throw std::invalid_argument("GRAD vector requires visible nonbusy Paint212/Select208 Paint-child target");
    vector_polyline_detail::admit_capture(d, packet);
}
bool same_owner(const Layer& a, const Layer& b) noexcept {
    if (a.opaque != b.opaque || a.family != b.family || !common(a.common, b.common) || a.specific != b.specific ||
        a.suffix != b.suffix || a.plane_suffix != b.plane_suffix || a.opaque_record != b.opaque_record ||
        a.current_plane != b.current_plane || a.runtime_vector_high_water != b.runtime_vector_high_water ||
        !vector_runtime_detail::face_colors_equal(a, b) || a.planes.size() != b.planes.size())
        return false;
    for (std::size_t i = 0; i < a.planes.size(); ++i) {
        const auto& x = a.planes[i];
        const auto& y = b.planes[i];
        if (x.opaque != y.opaque || x.family != y.family || !common(x.common, y.common) || x.specific != y.specific ||
            x.suffix != y.suffix || x.opaque_record != y.opaque_record || x.raster.has_value() != y.raster.has_value())
            return false;
    }
    return true;
}
GradationToolResult apply(DocumentData& d, const GradationToolSettings& settings, GradationAxisPacket axis,
                          GradationVectorOptions options, const FrozenVectorToolSelection* packet,
                          std::stop_token stop) {
    if (vector_shape_gradation_detail::target(d)) {
        if (packet)
            throw std::invalid_argument("Shape GRAD does not consume a spatial selection packet");
        return vector_shape_gradation_detail::apply(d, settings, axis, stop);
    }
    poll(stop);
    admit_capture(d, packet);
    // Existing typed sampler validates Type/Dither/axis/stops independently.
    // Native vector5F3430 never consumes Add, including retained raw integers.
    if (settings.stops.empty() || settings.stops.size() > gradation_max_stops)
        throw std::invalid_argument("GRAD needs bounded nonempty finite ordered stops");
    std::optional<float> previous;
    for (const auto& node : settings.stops) {
        if (!std::isfinite(node.position) || (previous && node.position < *previous))
            throw std::invalid_argument("GRAD stops must be finite and nondecreasing");
        previous = node.position;
    }
    auto checked = settings;
    checked.add = 0;
    (void)gradation_tool_pixel(checked, axis, axis.start_x, axis.start_y, 64);
    std::uint64_t storage{}, work{};
    vector_polyline_detail::reserve_document_snapshots(d, storage);
    const auto* native =
        packet ? &vector_selection_detail::reserve_vector_tool_selection(*packet, storage, work, stop) : nullptr;
    if ((options.app_flags & 1) && native && native->bypass() &&
        packet->source_snapshot().state != SelectionLayerState::Cleared)
        throw std::invalid_argument("GRAD state1 needs its full-carrier vector packet");
    auto stage = vector_polyline_detail::prepare_paint_target(d, storage, work, stop);
    auto& a = stage.archive;
    auto& owner = stage.layer;
    const auto plane = std::size_t(owner.current_plane);
    GradationToolResult result;
    result.handled = result.accepted = true;
    VectorBounds converter, material_bounds;
    std::vector<int> pending, faces;
    {
        Editor e(a.base, &a, owner, vector_graph_detail::BorderOwnerTag{}, stage.wire, stage.nodes, stage.references,
                 storage, work, stop);
        Integrator c(e);
        const bool spatial = options.app_flags & 1;
        const bool selected = spatial && native && !native->bypass();
        if (spatial && native && !native->bypass()) {
            if (!native->available())
                return result;
            auto converted = vector_selection_detail::gradation_transfer(c, *native, {owner.common.x, owner.common.y});
            converter = converted.converter_dirty;
            pending = std::move(converted.selected_regions);
        } else if (spatial || owner.planes[plane].common.flags[3] == 0) {
            for (int id : a.border.regions) {
                e.budget.charge();
                if (!e.value(a.regions, id).outer.members.empty())
                    pending.push_back(id);
            }
        } else {
            vector_material_detail::PaintLists list(owner.planes[plane]);
            for (int id : list.ids[0]) {
                e.budget.charge();
                const auto& face = e.value(a.faces, id);
                if (face.flags & 0x10000)
                    faces.push_back(id);
            }
        }
        // New parent and every exclusive stop precede old consumer detach.
        if (!selected || !pending.empty()) {
            VectorArchiveGradation gradient;
            gradient.flags =
                settings.type | (settings.dither_choice ? std::uint32_t(1u << (3 + settings.dither_choice)) : 0u);
            gradient.start_x = axis.start_x;
            gradient.start_y = axis.start_y;
            gradient.end_x = axis.end_x;
            gradient.end_y = axis.end_y;
            gradient.minor_ratio_bits = std::bit_cast<std::uint32_t>(axis.minor_ratio);
            const int material = c.create_material(10, plane, encode_vector_gradation(gradient));
            for (const auto& node : settings.stops) {
                e.budget.charge();
                gradient.stops.push_back(c.create_material(
                    9, plane, encode_vector_gradnode({node.color, std::bit_cast<std::uint32_t>(node.position), {}})));
                e.reference();
            }
            e.value(a.gradations, material) = encode_vector_gradation(gradient);
            if (faces.empty())
                for (int id : pending) {
                    e.budget.charge();
                    const auto region = e.value(a.regions, id);
                    int face = -1;
                    for (int candidate : region.faces)
                        if (c.face_planes().at(candidate) == plane) {
                            face = candidate;
                            break;
                        }
                    if (face < 0)
                        face = c.create_face(plane, id, {id, 1, 0, -1});
                    faces.push_back(face);
                }
            for (int id : faces) {
                e.budget.charge();
                const int region = e.value(a.faces, id).region;
                c.replace_face_gradation(id, material);
                vector_graph_detail::unite(material_bounds, e.value(a.regions, region).outer.archived_bounds);
            }
            result.performed = !faces.empty();
            if (faces.empty())
                c.erase_orphan_gradation(plane, material);
        }
        VectorBounds history = selected ? converter : material_bounds;
        // 5F432F: single pending materializer after all Face assignments.
        if (positive(history))
            vector_graph_detail::unite(history, c.materialize_regions(pending));
        c.publish();
        result.dirty = pixel_rect(material_bounds);
        result.history_dirty = history_rect(history);
        result.history_context = history;
    }
    store_vector_paint_archive(owner, a);
    const auto& before = d.layers[std::size_t(d.current_layer)];
    result.storage_changed = owner.specific != before.specific ||
                             owner.runtime_vector_high_water != before.runtime_vector_high_water ||
                             !vector_runtime_detail::face_colors_equal(owner, before);
    for (std::size_t i = 0; i < owner.planes.size(); ++i)
        result.storage_changed |= owner.planes[i].specific != before.planes[i].specific;

    if (!result.storage_changed)
        return result;
    vector_tool_output_detail::admit_output(owner, &a, storage, work, stop);
    poll(stop);
    d.layers[std::size_t(d.current_layer)] = std::move(owner);
    return result;
}
}  // namespace retas::vector_gradation_detail
