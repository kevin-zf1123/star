#include "retas/capacity.hpp"
#include "retas/vector_airbrush_effect.hpp"
#include "retas/numeric.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/plane_operations.hpp"
#include "../raster/airbrush_texture_kernel.hpp"
#include "../../document/modal_document_guard.hpp"
#include "../../vector/geometry/vector_boundary_integrate.hpp"
#include "../../vector/edit/vector_fill_boundary.hpp"
#include "../../vector/vector_paint_graph_input.hpp"
#include "vector_eraser_group.hpp"
#include "../../vector/vector_native_mask_scope.hpp"
#include "../../vector/render/vector_face_program.hpp"
#include "../../io/cel/vector_face_projection.hpp"
#include <set>

namespace retas {
namespace {
using namespace vector_graph_detail;
using vector_material_detail::poll;
using vector_probe_detail::Budget;
using numeric_detail::binary64;
constexpr std::uint64_t max_bytes = retas::capacity::bytes, max_work = retas::capacity::counter,
                        max_wire = retas::capacity::section;
bool paint(unsigned f) {
    return f == 0x22100001 || f == 0x22100002;
}
bool line(unsigned f) {
    return f == 0x21110001 || f == 0x21120001 || f == 0x21210001 || f == 0x21220001;
}
bool positive(VectorBounds b) {
    return b.left < b.right && b.top < b.bottom;
}
int edge(double v) {
    if (!std::isfinite(v) || v < INT32_MIN || v > INT32_MAX)
        throw std::invalid_argument("Airbrush coordinate exceeds signed32 domain");
    return int(v);
}
VectorBounds inflate(VectorBounds b, int halo) {
    return {edge(double(b.left) - halo), edge(double(b.top) - halo), edge(double(b.right) + halo),
            edge(double(b.bottom) + halo)};
}
VectorBounds scaled(VectorBounds b, double ratio) {
    return {edge(binary64(b.left * ratio)), edge(binary64(b.top * ratio)), edge(binary64(b.right * ratio)),
            edge(binary64(b.bottom * ratio))};
}
Rect rectangle(VectorBounds b) {
    return {b.left, b.top, edge(double(b.right) - b.left), edge(double(b.bottom) - b.top)};
}
struct Resources {
    std::uint64_t storage{}, work{}, wire{}, nodes{}, refs{};
    void bytes(std::uint64_t n) { charge(storage, n, max_bytes, "Vector Airbrush staging size overflow"); }
    void visits(std::uint64_t n) { charge(work, n, max_work, "Vector Airbrush work overflow"); }
};
void admit(const DocumentData& d, const RegionSelection& s, Resources& r, std::stop_token stop) {
    poll(stop);
    if (!can_apply_vector_airbrush_effect(d))
        throw std::invalid_argument("Vector Airbrush requires visible operable Paint/Select and visible Paint child");
    const auto& l = d.layers[std::size_t(d.current_layer)];
    const auto& c = l.common;
    if (c.width < 1 || c.height < 1 || c.width > retas::capacity::extent || c.height > retas::capacity::extent ||
        (c.depth != 32 && c.depth != 64) || !std::isfinite(c.resolution) || c.resolution <= 0 ||
        !std::isfinite(d.base.dpi) || d.base.dpi <= 0)
        throw std::invalid_argument("Vector Airbrush requires bounded32/64 owner");
    if (l.planes.size() > retas::capacity::count)
        throw std::length_error("Vector Airbrush child count count overflow");
    r.wire = l.specific.size();
    if (r.wire > max_wire)
        throw std::length_error("Vector Airbrush source wire size overflow");
    for (const auto& p : l.planes) {
        poll(stop);
        if (p.opaque || p.raster || (!paint(p.family) && !line(p.family)) || p.common.width || p.common.height ||
            p.common.depth || !std::isfinite(p.common.resolution) || p.common.resolution <= 0)
            throw std::invalid_argument("Vector Airbrush unsupported vector sibling metadata");
        charge(r.wire, p.specific.size(), max_wire, "Vector Airbrush source wire size overflow");
    }
    vector_paint_input_detail::admit_graph_prefix(l, r.work, stop);
    std::uint64_t snapshot{};
    modal_detail::data_charge(d, snapshot);
    r.bytes(4 * snapshot + 16 * r.wire + 4096 * 512);
    r.visits(6 * snapshot + 12 * r.wire);
    if (int(s.state) < 0 || int(s.state) > 4 || s.bounds.width < 0 || s.bounds.height < 0)
        throw std::invalid_argument("Vector Airbrush invalid selection state");
    if (s.mask) {
        const auto w = s.mask->width(), h = s.mask->height();
        if (w < 0 || h < 0 || w > retas::capacity::extent || h > retas::capacity::extent)
            throw std::length_error("Vector Airbrush selection dimensions exceed bounds");
        r.bytes(2 * ((std::uint64_t(w) + 31) / 32 * h * 4 +
                     ((std::uint64_t(w) + 255) / 256) * ((std::uint64_t(h) + 255) / 256)));
        r.visits(8 * std::uint64_t(w) * h);
    }
}
void count(const VectorPaintArchive& a, const Layer& l, Resources& r) {
    r.nodes = a.base.vertices.size() + a.base.scales.size() + a.base.subcurves.size() + a.base.models.size() +
              a.base.crosspoints.size() + a.base.lines.size() + a.loops.size() + a.regions.size() + a.faces.size() +
              a.gradnodes.size() + a.gradations.size() + a.textures.size();
    r.refs = a.border.vertices.size() + a.border.models.size() + a.border.regions.size();
    for (const auto& v : a.base.vertices)
        r.refs += v.value.subcurves.size();
    for (const auto& s : a.base.subcurves)
        r.refs += s.value.scales.size();
    for (const auto& m : a.base.models)
        r.refs += m.value.subcurves.size() + 2;
    for (const auto& lc : a.base.lines)
        r.refs += lc.value.members.size();
    for (const auto& loop : a.loops)
        r.refs += loop.value.members.size();
    for (const auto& region : a.regions)
        r.refs += region.value.outer.members.size() + region.value.holes.size() + region.value.faces.size();
    for (const auto& p : l.planes)
        if (paint(p.family)) {
            vector_material_detail::PaintLists lists(p);
            for (const auto& ids : lists.ids)
                r.refs += ids.size();
        } else
            r.refs += vector_line_plane_references(p).size();
}
vector_probe_detail::Scope scope(const RegionSelection& s, const CommonElement& owner, double dpi, Budget b) {
    const auto dx = std::int64_t(s.origin[0]) - owner.x, dy = std::int64_t(s.origin[1]) - owner.y;
    if (s.state == SelectionLayerState::Rectangle) {
        const auto q = s.bounds;
        return vector_probe_detail::Scope::rectangle({edge(16.0 * (q.x + dx)), edge(16.0 * (q.y + dy)),
                                                      edge(16.0 * (std::int64_t(q.x) + q.width + dx)),
                                                      edge(16.0 * (std::int64_t(q.y) + q.height + dy))});
    }
    if (int(s.state) >= 3)
        return vector_menu_scope_detail::selection(s, {dx, dy}, s.bounds, dpi, selection_carrier_dpi(s, dpi), b);
    return {};
}
VectorBounds extent(const BinaryMask& mask, Budget b) {
    VectorBounds q;
    bool found = false;
    for (int y = 0; y < mask.height(); ++y) {
        b.charge(mask.width());
        for (int x = 0; x < mask.width(); ++x)
            if (mask.test(x, y)) {
                if (!found) {
                    q = {x, y, x + 1, y + 1};
                    found = true;
                } else {
                    q.left = std::min(q.left, x);
                    q.top = std::min(q.top, y);
                    q.right = std::max(q.right, x + 1);
                    q.bottom = std::max(q.bottom, y + 1);
                }
            }
    }
    return q;
}
VectorAirbrushEffectResult failure(std::stop_token stop, const std::exception& e) {
    VectorAirbrushEffectResult out;
    if (stop.stop_requested()) {
        out.handled = true;
        out.cancelled = true;
    } else
        out.error = e.what();
    return out;
}
VectorAirbrushEffectResult apply(DocumentData& d, const VectorAirbrushEffectRequest& request,
                                 const RegionSelection& selection, Resources& costs, std::stop_token stop) {
    poll(stop);
    const auto index = std::size_t(d.current_layer);
    auto owner = d.layers[index];
    auto a = decode_vector_paint_archive(owner);
    count(a, owner, costs);
    Budget budget{costs.work, stop};
    vector_fill_detail::validate_paint_owners(a, owner, budget);
    const auto& c = owner.common;
    const auto plane = std::size_t(owner.current_plane);
    const auto& child = owner.planes[plane];
    if (!std::isfinite(a.border.common.resolution) || a.border.common.resolution <= 0)
        throw std::invalid_argument("Vector Airbrush invalid Border DPI");
    auto radius = std::optional<std::int32_t>{request.settings.effect_size_px};
    if (request.use_millimeters) {
        const auto mm = request.settings.effect_size_mm;
        if (!std::isfinite(mm) || mm < 0)
            throw std::invalid_argument("Invalid vector Airbrush physical size");
        radius = legacy_rt_double_to_int(binary64(binary64(mm * c.resolution) * 0.03937007874015748));
    }
    if (!radius || *radius < 0 || *radius > 4096)
        throw std::invalid_argument("Vector Airbrush radius exceeds0..4096");
    const auto flags = request.app_flags.value_or(selection.vector_flags);
    const bool selected = (flags & 1) != 0;
    const bool bypass = selected ? selection.state == SelectionLayerState::Cleared : child.common.flags[3] == 0;
    const auto query = selected ? scope(selection, c, d.base.dpi, budget) : vector_probe_detail::Scope{};
    vector_probe_detail::PaintGraph graph(a, budget);
    vector_material_detail::PaintLists lists(child);
    std::map<int, int> faces;
    for (int id : lists.ids[0]) {
        budget.charge();
        if (!faces.emplace(record(a.faces, id).value.region, id).second)
            throw std::invalid_argument("Vector Airbrush competing Region Faces");
    }
    std::vector<int> regions, face_ids;
    std::set<std::uint64_t> colors;
    VectorBounds raw;
    costs.bytes(a.border.regions.size() * 128 + 65536 * sizeof(Pixel));
    for (int id : a.border.regions) {
        budget.charge();
        const auto& region = record(a.regions, id).value;
        if (region.outer.members.empty())
            continue;
        const auto it = faces.find(id);
        const auto* face = it == faces.end() ? nullptr : &record(a.faces, it->second).value;
        if (!bypass) {
            if (face && !(face->flags & 1))
                continue;
            if (!selected && (!face || !(face->flags & 0x10000)))
                continue;
            if (selected && int(selection.state) >= 2 &&
                !graph.matches(region, query, false, a.border.common.resolution, costs.storage, budget))
                continue;
        }
        regions.push_back(id);
        if (face)
            face_ids.push_back(it->second);
        colors.insert(face ? face->color : 0x0000ffffffffffffull);
        unite(raw, region.outer.archived_bounds);
    }
    VectorAirbrushEffectResult result;
    result.handled = true;
    result.regions = regions.size();
    result.color_classes = colors.size();
    if (colors.size() <= 1)
        return result;
    auto q = inflate(scaled(raw, binary64(c.resolution / child.common.resolution)), 1);
    const auto blocks = ((std::uint64_t(c.width) + 255) / 256) * ((std::uint64_t(c.height) + 255) / 256);
    costs.bytes(blocks * 65536 * (c.depth / 8) + ((std::uint64_t(c.width) + 31) / 32) * c.height * 4 + blocks);
    costs.visits(std::uint64_t(c.width) * c.height * 4);
    Raster scratch(c.width, c.height, c.depth, c.resolution);
    BinaryMask mask(c.width, c.height);
    // Projection may transfer Texture leaves, so it owns a separate archive.
    auto projection_source = a;
    auto projected = vector_archive_detail::project_shape_faces(projection_source, face_ids, costs.storage);
    std::vector<vector_render_detail::FaceOccurrence> occurrences;
    for (auto& p : projected) {
        auto& f = p.face;
        occurrences.push_back(
            {&f.geometry, f.region_bounds, f.region_bounds, f.model_bounds, f.loop_bounds, f.texture_recipe});
    }
    const VectorBounds drawing{std::clamp(q.left, 0, c.width), std::clamp(q.top, 0, c.height),
                               std::clamp(q.right, 0, c.width), std::clamp(q.bottom, 0, c.height)};
    const VectorRenderContext context{c.width, c.height, c.depth, c.resolution, 16, {}, drawing, 1};
    auto programs =
        vector_render_detail::prepare_shape_face_programs(occurrences, context, {costs.storage, costs.work}, stop);
    vector_render_detail::complete_face_programs(programs, stop);
    costs.storage = programs.costs.storage;
    costs.work = programs.costs.work;
    const auto drawn = vector_render_detail::face_program_blocks(programs);
    for (std::size_t i = 0; i < occurrences.size(); ++i)
        for (const auto block : drawn) {
            budget.charge();
            if (!vector_render_detail::face_program_has_block(programs, i, block))
                continue;
            const int stride = block.right - block.left;
            const auto n = std::uint64_t(stride) * (block.bottom - block.top);
            budget.charge(2 * n);
            std::vector<Pixel> tile(n);
            for (int y = block.top; y < block.bottom; ++y)
                for (int x = block.left; x < block.right; ++x)
                    tile[std::size_t(y - block.top) * stride + x - block.left] = scratch.pixel(x, y);
            if (vector_render_detail::paint_shape_face_program(programs, i, block, tile, context, stop, true))
                for (int y = block.top; y < block.bottom; ++y)
                    for (int x = block.left; x < block.right; ++x)
                        scratch.set_pixel(x, y, tile[std::size_t(y - block.top) * stride + x - block.left]);
        }
    for (int id : regions)
        graph.stencil_into(record(a.regions, id).value, drawing, 16, {}, binary64(c.resolution * 16), mask,
                           costs.storage, budget);
    if (selected && int(selection.state) >= 2) {
        vector_eraser_detail::cleanup_region_selection(
            mask, selection, selection_carrier_size(selection, d.base.width(), d.base.height()), c, rectangle(q), 1,
            budget, c.resolution, selection_carrier_dpi(selection, d.base.dpi));
        q = extent(mask, budget);
        if (!positive(q))
            return result;
    }
    auto w = inflate(q, *radius + 1);
    const bool profile = colors.size() <= 250;
    if (profile) {
        const VectorBounds clipped{std::max(0, w.left), std::max(0, w.top), std::min(c.width, w.right),
                                   std::min(c.height, w.bottom)};
        if (positive(clipped))
            w = clipped;
    }
    std::vector<Pixel> profiles;
    for (auto color : colors)
        profiles.push_back(unpack_plane_split_pff_color(color));
    result.changed_pixels = airbrush_texture_detail::mean(scratch, profiles, *radius, false, &mask, w,
                                                          profile ? airbrush_texture_detail::MeanSource::Profiles
                                                                  : airbrush_texture_detail::MeanSource::Surface,
                                                          {costs.storage, costs.work}, stop);
    scratch = airbrush_texture_detail::dilate_twice(scratch, w, {costs.storage, costs.work}, stop);
    const auto bounds = rectangle(w);
    if (bounds.width < 1 || bounds.height < 1 || bounds.width > retas::capacity::extent ||
        bounds.height > retas::capacity::extent)
        throw std::length_error("Vector Airbrush Texture dimensions exceed bounds");
    costs.bytes(((std::uint64_t(bounds.width) + 255) / 256) * ((std::uint64_t(bounds.height) + 255) / 256) * 65536 *
                (c.depth / 8));
    budget.charge(std::uint64_t(bounds.width) * bounds.height);
    Raster image(bounds.width, bounds.height, c.depth, c.resolution);
    for (int y = 0; y < image.height; ++y) {
        poll(stop);
        for (int x = 0; x < image.width; ++x)
            image.set_pixel(x, y,
                            scratch.contains(x + w.left, y + w.top) ? scratch.pixel(x + w.left, y + w.top) : Pixel{});
    }
    VectorArchiveTexture material;
    material.offscreen = airbrush_texture_detail::raw_offscreen(image, {costs.storage, costs.work}, stop);
    material.flags = 0x12;
    const double ratio = binary64(child.common.resolution / c.resolution);
    material.origin_x = edge(binary64(w.left * ratio));
    material.origin_y = edge(binary64(w.top * ratio));
    material.scale_x_bits = material.scale_y_bits = std::bit_cast<std::uint32_t>(16.0f);
    {
        Editor edit(a.base, &a, owner, BorderOwnerTag{}, costs.wire, costs.nodes, costs.refs, costs.storage, costs.work,
                    stop);
        vector_boundary_detail::Integrator integrator(edit);
        const int texture = integrator.create_material(11, plane, encode_vector_texture(material));
        for (int id : regions) {
            budget.charge();
            const auto f = faces.find(id);
            if (f == faces.end())
                integrator.create_face(plane, id, {id, 4, 0, texture});
            else
                integrator.replace_face_texture(f->second, texture);
        }
        integrator.publish();
    }
    store_vector_paint_archive(owner, a);
    count(a, owner, costs);
    std::uint64_t wire = owner.specific.size();
    if (wire > max_wire)
        throw std::length_error("Vector Airbrush output wire size overflow");
    for (const auto& p : owner.planes)
        charge(wire, p.specific.size(), max_wire, "Vector Airbrush output wire size overflow");
    result.performed = true;
    result.dirty = rectangle(q);
    result.texture_window = w;
    result.history_window = scaled(w, ratio);
    poll(stop);
    d.layers[index] = std::move(owner);
    return result;
}
}  // namespace
bool can_apply_vector_airbrush_effect(const DocumentData& d) noexcept {
    if (d.current_layer < 0 || std::size_t(d.current_layer) >= d.layers.size())
        return false;
    const auto& l = d.layers[std::size_t(d.current_layer)];
    const auto* p = d.active_plane();
    return !l.opaque && (l.family == 0x21200000 || l.family == 0x20800000) && l.common.flags[1] &&
           l.common.runtime_operable && p && !p->opaque && !p->raster && paint(p->family) && p->common.flags[1];
}
VectorAirbrushEffectResult apply_vector_airbrush_effect(DocumentData& d, const VectorAirbrushEffectRequest& r,
                                                        const RegionSelection& s, std::stop_token stop) {
    try {
        Resources costs;
        admit(d, s, costs, stop);
        return apply(d, r, s, costs, stop);
    } catch (const std::exception& e) {
        return failure(stop, e);
    }
}
VectorAirbrushEffectResult execute_vector_airbrush_effect(Document& d, const VectorAirbrushEffectRequest& request,
                                                          std::stop_token stop) {
    try {
        const auto settled = [&] {
            return !d.has_floating_selection() && !d.has_floating_transform() && !d.has_frame_move() &&
                   !d.has_vanishing_point_move() && !d.has_text_preview();
        };
        if (!settled())
            throw std::logic_error("Vector Airbrush requires settled artwork");
        const auto captured_request = request;
        const auto generation = d.state_generation(), selection_generation = d.region_selection_generation();
        const auto app = d.application_vector_selection_flags;
        const auto indication = d.vector_indication_active;
        const auto selection = d.region_selection;
        const auto mask_generation = selection.mask ? selection.mask->mutation_generation() : 0;
        Resources costs;
        admit(d.data, selection, costs, stop);
        auto actual = selection;
        if (actual.mask)
            actual.mask = std::make_shared<const BinaryMask>(*actual.mask);
        const auto source = modal_detail::frozen(d.data, stop);
        const auto current = [&] {
            return settled() && d.state_generation() == generation &&
                   d.region_selection_generation() == selection_generation &&
                   d.application_vector_selection_flags == app && d.vector_indication_active == indication &&
                   d.region_selection == selection &&
                   (!selection.mask || selection.mask->mutation_generation() == mask_generation) &&
                   modal_detail::selection_same(d.region_selection, actual, stop) &&
                   modal_detail::data_same(d.data, source);
        };
        if (!current())
            throw std::logic_error("Vector Airbrush source changed during capture");
        auto r = captured_request;
        if (!r.app_flags)
            r.app_flags = app.value_or(selection.vector_flags);
        auto candidate = source;
        auto result = apply(candidate, r, actual, costs, stop);
        if (!current()) {
            result.handled = false;
            result.performed = false;
            result.stale = true;
            result.error = "Vector Airbrush source changed before publication";
            return result;
        }
        if (result.performed) {
            const auto b = result.history_window;
            d.publish_vector_tool_content(std::move(candidate), "Airbrush Effect", generation, current,
                                          std::array<std::int32_t, 4>{b.left, b.top, b.right, b.bottom}, stop, true);
            result.history_recorded = true;
        }
        return result;
    } catch (const std::exception& e) {
        return failure(stop, e);
    }
}
}  // namespace retas
