#include "retas/capacity.hpp"
#include "retas/vector_fill_menu.hpp"
#include "retas/vector_color_metadata.hpp"
#include "vector_fill_menu_transfer.hpp"
#include "../vector_polyline_paint.hpp"
#include "../../document/modal_document_guard.hpp"
#include "../vector_tool_output_admission.hpp"
#include "vector_fill_boundary.hpp"
#include "vector_gray_line_direct.hpp"
#include "vector_gray_line_spatial.hpp"
#include "../vector_native_mask_scope.hpp"
#include <type_traits>

namespace retas {
namespace {
using vector_boundary_detail::Integrator;
using vector_graph_detail::Editor;
using vector_material_detail::charge;
using vector_material_detail::poll;
using vector_probe_detail::Budget;
constexpr std::uint64_t max_storage = retas::capacity::bytes, max_wire = retas::capacity::section;
bool paint(unsigned tag) {
    return tag == 0x22100001 || tag == 0x22100002;
}
bool line(unsigned tag) {
    return tag == 0x21110001 || tag == 0x21120001 || tag == 0x21210001 || tag == 0x21220001;
}
bool paint_owner(unsigned tag) {
    return tag == 0x21200000 || tag == 0x20800000;
}
bool line_owner(unsigned tag) {
    return tag == 0x22100000 || tag == 0x24400000 || tag == 0x20000200;
}
bool line_target(const DocumentData& d) {
    return d.active_plane() && line(d.active_plane()->family);
}
bool positive(VectorBounds b) {
    return b.left < b.right && b.top < b.bottom;
}
bool spatial(const VectorFillMenuRequest& r, const RegionSelection& s) {
    return (r.app_flags & 1) && s.state != SelectionLayerState::Cleared;
}
Rect work_rectangle(const DocumentData& d, const RegionSelection& s) {
    if (s.state != SelectionLayerState::Cleared)
        return s.bounds;
    const auto size = selection_carrier_size(s, d.base.width(), d.base.height());
    return {0, 0, size[0], size[1]};
}
bool intersects_owner(const DocumentData& d, const RegionSelection& s, Rect work) {
    const auto& c = d.layers[std::size_t(d.current_layer)].common;
    const auto x = std::int64_t(c.x) - s.origin[0], y = std::int64_t(c.y) - s.origin[1];
    // 66FD10 uses four strict edges; an internal zero-size logical box can
    // still pass and bind the actual mask extent through5C76E0.
    return std::int64_t(work.x) < x + c.width && std::int64_t(work.x) + work.width > x &&
           std::int64_t(work.y) < y + c.height && std::int64_t(work.y) + work.height > y;
}
Rect redraw(VectorBounds b) {
    if (!positive(b))
        return {};
    const auto l = std::int64_t(b.left) / 16 - 2, t = std::int64_t(b.top) / 16 - 2, r = std::int64_t(b.right) / 16 + 2,
               z = std::int64_t(b.bottom) / 16 + 2;
    return {vector_graph_detail::integer(double(l)), vector_graph_detail::integer(double(t)),
            vector_graph_detail::integer(double(r - l)), vector_graph_detail::integer(double(z - t))};
}
Rect translated(Rect r, const CommonElement& o) {
    if (!r.width || !r.height)
        return {};
    const auto x = std::int64_t(r.x) + o.x, y = std::int64_t(r.y) + o.y;
    if (x < INT32_MIN || y < INT32_MIN || x + r.width > INT32_MAX || y + r.height > INT32_MAX)
        throw std::invalid_argument("Fill document damage exceeds signed integer domain");
    return {int(x), int(y), r.width, r.height};
}
VectorFillMenuResult failure(std::stop_token stop, const std::exception& e) {
    VectorFillMenuResult r;
    if (stop.stop_requested()) {
        r.handled = true;
        r.cancelled = true;
    } else
        r.error = e.what();
    return r;
}
struct Resources {
    std::uint64_t wire{}, nodes{}, refs{}, storage{}, work{};
};
void reserve_mask_witness(const RegionSelection& s, Resources& r, std::stop_token stop) {
    if (s.mask) {
        const auto w = s.mask->width(), h = s.mask->height();
        if (w < 0 || h < 0 || w > retas::capacity::extent || h > retas::capacity::extent)
            throw std::length_error("Fill captured mask dimensions overflow");
        const auto width = std::uint64_t(w), height = std::uint64_t(h),
                   blocks = ((width + 255) / 256) * ((height + 255) / 256);
        const auto copy = sizeof(BinaryMask) + ((width + 31) / 32) * height * 4 + blocks;
        charge(r.storage, copy, max_storage, "Fill immutable mask staging size overflow");
        Budget{r.work, stop}.charge(8 * (width * height + blocks) + copy);
    }
}
void reserve_witness_work(const DocumentData& d, const RegionSelection& s, Resources& r, std::stop_token stop) {
    std::uint64_t bytes{};
    modal_detail::data_charge(d, bytes);
    // Freeze and repeated complete-current comparisons share the worker ledger.
    Budget{r.work, stop}.charge(6 * bytes);
    reserve_mask_witness(s, r, stop);
}

// Known selection snapshot/Common copies must fit beside the document witness
// before either the source clone or an automatic producer owns those bytes.
Resources reserve_producer_prefix(const DocumentData& d, const RegionSelection& s, Resources& r, std::stop_token stop) {
    Resources prefix;
    const auto& common = d.layers.at(std::size_t(d.current_layer)).common;
    const auto bytes = std::uint64_t(common.name.size()) + common.suffix.size();
    if (bytes > max_wire)
        throw std::length_error("Fill selection Common size overflow");
    prefix.storage = 4 * bytes + 4 * sizeof(CommonElement) + 2 * sizeof(RegionSelection) + 1024;
    if (s.mask) {
        const auto w = std::uint64_t(s.mask->width()), h = std::uint64_t(s.mask->height());
        prefix.storage += 2 * (sizeof(BinaryMask) + ((w + 31) / 32) * h * 4 + ((w + 255) / 256) * ((h + 255) / 256));
    }
    prefix.work = prefix.storage + 4;
    charge(r.storage, prefix.storage, max_storage, "Fill selection prefix staging size overflow");
    Budget{r.work, stop}.charge(prefix.work);
    return prefix;
}
bool packet_current(const FrozenVectorToolSelection& packet, const RegionSelection& s) {
    return packet.matches_source(s) && modal_detail::selection_same(packet.source_snapshot(), s);
}

// Borrowed framing admission precedes Layer/DocData snapshots and typed
// pool/list allocations. Typed decode later proves identities and reciprocity.
void graph_prefix(const Layer& l, Resources& resources, std::stop_token stop) {
    std::uint64_t nodes{}, refs{};
    Budget budget{resources.work, stop};
    const auto list = [&](Reader& r, std::size_t stride) {
        budget.charge();
        const auto n = r.i32();
        r.require_count(n, stride, retas::capacity::count);
        charge(refs, std::uint64_t(n), retas::capacity::counter, "Fill source references overflow");
        r.take(std::size_t(n) * stride);
    };
    Reader outer(l.specific);
    Reader base({}), face({});
    const bool has_paint = paint_owner(l.family);
    if (has_paint) {
        auto core = outer.section();
        (void)core.section();
        (void)core.section();
        base = core.section();
        face = core.section();
    } else {
        (void)outer.section();
        base = outer.section();
    }
    for (unsigned kind = 0; kind < (has_paint ? 12u : 6u); ++kind) {
        auto pool = kind < 6 ? base.section() : face.section();
        while (pool.remaining()) {
            budget.charge();
            charge(nodes, 1, retas::capacity::counter, "Fill source records overflow");
            (void)pool.i32();
            auto body = pool.section();
            switch (kind) {
            case 0:
                body.take(8);
                list(body, 4);
                break;
            case 2:
                body.take(20);
                list(body, 4);
                break;
            case 3:
                list(body, 4);
                body.take(56);
                for (int i = 0; i < 2; ++i)
                    if (body.i32() >= 0)
                        charge(refs, 1, retas::capacity::counter, "Fill source references overflow");
                break;
            case 5:
            case 6:
                list(body, 8);
                break;
            case 7: {
                auto loop = body.section();
                list(loop, 8);
                list(body, 4);
                list(body, 4);
                break;
            }
            default:
                break;
            }
        }
    }
    if (has_paint) {
        auto border = outer.section();
        (void)border.section();
        auto specific = border.section();
        auto topology = specific.section();
        list(topology, 4);
        list(topology, 4);
        list(specific, 4);
    }
    for (const auto& p : l.planes) {
        budget.charge();
        Reader plane(p.specific);
        if (paint(p.family)) {
            for (int i = 0; i < 3; ++i)
                list(plane, 4);
        } else if (p.family == 0x21110001 || p.family == 0x21120001)
            list(plane, 4);
        else if (p.family == 0x21210001 || p.family == 0x21220001) {
            auto topology = plane.section();
            list(topology, 4);
            list(topology, 4);
            auto lc = plane.section();
            list(lc, 4);
        }
    }
}
void metadata(const DocumentData& d, Resources& r, const FrozenVectorToolSelection* packet = nullptr,
              std::stop_token stop = {}, bool allow_paint_mode4 = false) {
    const auto& l = d.layers.at(std::size_t(d.current_layer));
    if (l.planes.size() > retas::capacity::count)
        throw std::length_error("Fill child count count overflow");
    std::uint64_t bytes = sizeof(Layer) + l.common.name.size() + l.common.suffix.size() + l.suffix.size() +
                          l.plane_suffix.size() + l.opaque_record.size();
    charge(r.wire, l.specific.size(), max_wire, "Fill source wire size overflow");
    for (const auto& p : l.planes) {
        poll(stop);
        charge(r.wire, p.specific.size(), max_wire, "Fill source wire size overflow");
        charge(bytes,
               sizeof(Plane) + p.common.name.size() + p.common.suffix.size() + p.suffix.size() + p.opaque_record.size(),
               retas::capacity::counter, "Fill source metadata size overflow");
    }
    if (bytes > retas::capacity::bytes)
        throw std::length_error("Fill source metadata size overflow");
    graph_prefix(l, r, stop);
    // Opaque tails and complete current-data snapshots are admitted before
    // cloning, while old Undo/Redo revisions remain unborrowed.
    charge(r.storage, 4 * bytes + 16 * r.wire + 4096 * 512, max_storage, "Fill staging size overflow");
    Budget{r.work, stop}.charge(8 * r.wire);
    vector_polyline_detail::reserve_document_snapshots(d, r.storage);
    vector_tool_output_detail::admit_metadata(l, allow_paint_mode4);
    if (packet)
        (void)vector_selection_detail::reserve_vector_tool_selection(*packet, r.storage, r.work, stop);
}
void counts(const VectorPaintArchive& a, const Layer& l, Resources& r) {
    r.nodes = a.base.vertices.size() + a.base.scales.size() + a.base.subcurves.size() + a.base.models.size() +
              a.base.crosspoints.size() + a.base.lines.size() + a.loops.size() + a.regions.size() + a.faces.size() +
              a.gradnodes.size() + a.gradations.size() + a.textures.size();
    r.refs = a.border.vertices.size() + a.border.models.size() + a.border.regions.size();
    for (const auto& v : a.base.vertices)
        r.refs += v.value.subcurves.size();
    for (const auto& s : a.base.subcurves)
        r.refs += s.value.scales.size();
    for (const auto& m : a.base.models) {
        r.refs += m.value.subcurves.size();
        for (int cp : m.value.crosspoints)
            r.refs += cp >= 0;
    }
    for (const auto& lc : a.base.lines)
        r.refs += lc.value.members.size();
    for (const auto& loop : a.loops)
        r.refs += loop.value.members.size();
    for (const auto& region : a.regions)
        r.refs += region.value.outer.members.size() + region.value.holes.size() + region.value.faces.size();
    for (const auto& p : l.planes) {
        if (paint(p.family)) {
            vector_material_detail::PaintLists list(p);
            for (const auto& ids : list.ids)
                r.refs += ids.size();
        } else if (line(p.family)) {
            r.refs += vector_line_plane_references(p).size();
            if (p.family == 0x21210001 || p.family == 0x21220001) {
                const auto topology = vector_line_plane_topology(p);
                r.refs += topology.vertices.size() + topology.models.size();
            }
        }
    }
}
// A conservative in-memory bound for the private whole0 copy, computed
// from borrowed validated records before any owning archive/owner allocation.
std::uint64_t scratch_reservation(const VectorPaintArchive& a, const Layer& owner, Resources& r, std::stop_token stop) {
    std::uint64_t bytes = sizeof(Layer) + sizeof(VectorPaintArchive) + sizeof(Plane);
    const auto add = [&](std::uint64_t n) {
        poll(stop);
        charge(bytes, n, max_wire, "Fill selection scratch size overflow");
    };
    const auto pool = [&](const auto& values) {
        for (const auto& v : values) {
            add(256 + v.suffix.size());
        }
    };
    pool(a.base.vertices);
    pool(a.base.scales);
    pool(a.base.subcurves);
    pool(a.base.models);
    pool(a.base.crosspoints);
    pool(a.base.lines);
    pool(a.loops);
    pool(a.regions);
    pool(a.faces);
    pool(a.gradnodes);
    pool(a.gradations);
    pool(a.textures);
    for (const auto& v : a.base.vertices)
        add(4 * v.value.subcurves.size());
    for (const auto& v : a.base.subcurves)
        add(4 * v.value.scales.size());
    for (const auto& v : a.base.models)
        add(4 * v.value.subcurves.size());
    for (const auto& v : a.base.lines)
        add(8 * v.value.members.size());
    for (const auto& v : a.loops)
        add(8 * v.value.members.size() + v.value.suffix.size());
    for (const auto& v : a.regions)
        add(8 * v.value.outer.members.size() + v.value.outer.suffix.size() +
            4 * (v.value.holes.size() + v.value.faces.size()));
    for (const auto* values : {&a.gradnodes, &a.gradations, &a.textures})
        for (const auto& v : *values)
            add(v.value.size());
    add(a.base.header_suffix.size() + a.base.body_suffix.size() + a.base.layer_suffix.size() +
        a.face_header_suffix.size() + a.face_body_suffix.size() + a.core_suffix.size() + a.outer_suffix.size());
    add(a.border.common.name.size() + a.border.common.suffix.size() + a.border.topology_suffix.size() +
        a.border.specific_suffix.size() + a.border.record_suffix.size() +
        4 * (a.border.vertices.size() + a.border.models.size() + a.border.regions.size()));
    add(owner.common.name.size() + owner.common.suffix.size() + owner.specific.size() + owner.suffix.size() +
        owner.plane_suffix.size() + owner.opaque_record.size());
    for (const auto& p : owner.planes)
        add(sizeof(Plane) + p.common.name.size() + p.common.suffix.size() + p.specific.size() + p.suffix.size() +
            p.opaque_record.size());
    charge(r.storage, 4 * bytes + 4096 * 512, max_storage, "Fill selection scratch staging size overflow");
    Budget{r.work, stop}.charge(4 * bytes);
    return bytes;
}
struct Stage {
    Layer owner;
    VectorPaintArchive archive;
};
Stage prepare(const DocumentData& d, Resources& r, std::stop_token stop) {
    poll(stop);
    const auto& l = d.layers[std::size_t(d.current_layer)];
    const auto& p = *d.active_plane();
    if ((l.common.depth != 32 && l.common.depth != 64) || l.common.width <= 0 || l.common.height <= 0 ||
        l.common.width > retas::capacity::extent || l.common.height > retas::capacity::extent ||
        !std::isfinite(d.base.dpi) || d.base.dpi <= 0 || !std::isfinite(l.common.resolution) ||
        l.common.resolution <= 0 || p.common.resolution != numeric_detail::binary64(l.common.resolution * 16) ||
        p.common.width || p.common.height || p.common.depth)
        throw std::invalid_argument("Fill modern consumer requires bounded native16x32/64 Paint target");
    for (std::size_t i = 0; i < l.planes.size(); ++i) {
        poll(stop);
        const auto& q = l.planes[i];
        if (q.opaque || q.raster || (!paint(q.family) && !line(q.family)) ||
            q.common.resolution != p.common.resolution || q.common.width || q.common.height || q.common.depth)
            throw std::invalid_argument("Fill unsupported vector sibling metadata");
        if (line(q.family))
            (void)validated_vector_plane_line_references(l, i);
    }
    Stage out{l, decode_vector_paint_archive(l)};
    if (out.archive.border.common.resolution != p.common.resolution)
        throw std::invalid_argument("Fill Border density differs from Paint grid");
    counts(out.archive, out.owner, r);
    vector_fill_detail::validate_paint_owners(out.archive, out.owner, {r.work, stop});
    return out;
}
std::optional<FrozenVectorToolSelection> prepare_selection(const DocumentData& d, const VectorFillMenuRequest& request,
                                                           const RegionSelection& s,
                                                           const std::optional<FrozenVectorToolSelection>& packet,
                                                           std::stop_token stop) {
    if (line_target(d)) {
        if (packet)
            throw std::invalid_argument("Line Gray uses actual raster selection, not a Paint indication packet");
        return {};
    }
    if (!spatial(request, s))
        return {};
    if (packet) {
        if (!packet_current(*packet, s) || packet->bypass())
            throw std::invalid_argument("Fill frozen packet differs from actual616950 selection");
        return packet;
    }
    if (s.state == SelectionLayerState::VectorIndicated)
        throw std::invalid_argument("Fill state4 requires actual frozen208 cache");
    auto common = d.layers[std::size_t(d.current_layer)].common;
    common.width = d.base.width();
    common.height = d.base.height();
    common.resolution = d.base.dpi;
    return prepare_gradation_vector_tool_selection(s, common, selection_carrier_dpi(s, d.base.dpi), stop);
}

vector_probe_detail::Scope line_scope(const RegionSelection& s, const CommonElement& owner, double dpi, Budget budget) {
    const int state = int(s.state);
    if (state < 1 || state > 4 || s.bounds.width < 0 || s.bounds.height < 0)
        throw std::invalid_argument("Line Gray requires valid actual spatial selection");
    const auto raw = [](std::int64_t n) {
        if (n < -134217727 / 16 || n > 134217727 / 16)
            throw std::invalid_argument("Line Gray scope exceeds bounded raw domain");
        return int(n * 16);
    };
    const auto dx = std::int64_t(s.origin[0]) - owner.x, dy = std::int64_t(s.origin[1]) - owner.y;
    if (state <= 2) {
        const auto& b = s.bounds;
        return vector_probe_detail::Scope::rectangle({raw(std::int64_t(b.x) + dx), raw(std::int64_t(b.y) + dy),
                                                      raw(std::int64_t(b.x) + b.width + dx),
                                                      raw(std::int64_t(b.y) + b.height + dy)});
    }
    if (!s.mask)
        throw std::invalid_argument("Line Gray requires actual state3/4 raster backing");
    return vector_menu_scope_detail::selection(s, {dx, dy}, s.bounds, dpi, selection_carrier_dpi(s, dpi), budget);
}
VectorFillMenuResult apply_line_gray(DocumentData& d, const VectorFillMenuRequest& request,
                                     const RegionSelection& selection, Resources& r, std::stop_token stop) {
    const auto& original = d.layers.at(std::size_t(d.current_layer));
    Layer owner;
    VectorLineArchive graph;
    std::optional<VectorPaintArchive> painting;
    if (paint_owner(original.family)) {
        auto stage = prepare(d, r, stop);
        owner = std::move(stage.owner);
        painting = std::move(stage.archive);
    } else {
        const auto& c = original.common;
        const auto density = numeric_detail::binary64(c.resolution * 16);
        if ((c.depth != 32 && c.depth != 64) || c.width <= 0 || c.height <= 0 || c.width > retas::capacity::extent ||
            c.height > retas::capacity::extent || !std::isfinite(d.base.dpi) || d.base.dpi <= 0 ||
            !std::isfinite(c.resolution) || c.resolution <= 0 || !std::isfinite(density))
            throw std::invalid_argument("Line Gray requires bounded native16x32/64 Line/Temp owner");
        for (const auto& p : original.planes)
            if ((original.family == 0x20000200 ? !line(p.family)
                                               : (p.family != 0x21210001 && p.family != 0x21220001)) ||
                p.opaque || p.raster || p.common.width || p.common.height || p.common.depth ||
                p.common.resolution != density)
                throw std::invalid_argument(
                    "Line Gray requires native Vert-Line siblings, or mixed Line siblings on Temp");
        vector_geometry_detail::validate(original, r.storage, r.work, stop);
        owner = original;
        graph = decode_vector_line_archive(original);
        r.nodes = graph.vertices.size() + graph.scales.size() + graph.subcurves.size() + graph.models.size() +
                  graph.crosspoints.size() + graph.lines.size();
        r.refs = 0;
        for (const auto& v : graph.vertices)
            r.refs += v.value.subcurves.size();
        for (const auto& s : graph.subcurves)
            r.refs += s.value.scales.size();
        for (const auto& m : graph.models)
            r.refs +=
                m.value.subcurves.size() + std::ranges::count_if(m.value.crosspoints, [](int id) { return id >= 0; });
        for (const auto& l : graph.lines)
            r.refs += l.value.members.size();
        for (std::size_t i = 0; i < owner.planes.size(); ++i) {
            Budget{r.work, stop}.charge(4 * r.wire);
            const auto ids = validated_vector_plane_line_references(owner, i);
            const auto topology = vector_line_plane_topology(owner.planes[i]);
            r.refs += ids.size() + topology.vertices.size() + topology.models.size();
        }
    }
    auto& base = painting ? painting->base : graph;
    const auto plane = std::size_t(owner.current_plane);
    const auto color =
        vector_fill_menu_color(request.color, owner.planes[plane].common.opacity_mode, request.operation);
    VectorFillMenuResult result;
    result.handled = result.accepted = true;
    if (spatial(request, selection)) {
        const auto scope = line_scope(selection, owner.common, d.base.dpi, {r.work, stop});
        const auto changed =
            vector_gray_detail::gray_spatial(base, painting ? &*painting : nullptr, owner, plane, scope, color, r.wire,
                                             r.nodes, r.refs, r.storage, r.work, stop);
        result.performed = changed.performed;
        result.changed_bounds = changed.changed;
        result.context_dirty = changed.context;
    } else {
        const bool force = (request.app_flags & 1) || !owner.planes[plane].common.flags[3];
        const bool skip = force || (request.app_flags & 0x20);
        Editor editor(base, painting ? &*painting : nullptr, owner, plane, r.wire, r.nodes, r.refs, r.storage, r.work,
                      stop);
        const auto changed = vector_gray_detail::gray_direct(editor, color, skip, force);
        result.performed = changed.performed;
        result.changed_bounds = changed.changed;
        result.context_dirty = changed.context;
    }
    if (painting)
        store_vector_paint_archive(owner, *painting);
    else
        owner.specific = encode_vector_line_archive(base);
    std::uint64_t output = owner.specific.size();
    for (const auto& p : owner.planes)
        charge(output, p.specific.size(), max_wire, "Line Gray encoded output size overflow");
    if (output > max_wire)
        throw std::length_error("Line Gray encoded output size overflow");
    result.storage_changed = owner.specific != original.specific ||
                             owner.runtime_vector_high_water != original.runtime_vector_high_water ||
                             !vector_runtime_detail::face_colors_equal(owner, original);
    for (std::size_t i = 0; i < owner.planes.size(); ++i)
        result.storage_changed |= owner.planes[i].specific != original.planes[i].specific;
    result.dirty = result.performed ? redraw(result.changed_bounds) : Rect{};
    vector_tool_output_detail::admit_output(owner, painting ? &*painting : nullptr, r.storage, r.work, stop);
    poll(stop);
    d.layers[std::size_t(d.current_layer)] = std::move(owner);
    return result;
}
}  // namespace

bool can_apply_vector_fill_menu(const DocumentData& d, const VectorFillMenuRequest& r,
                                const RegionSelection& s) noexcept {
    if (d.current_layer < 0 || std::size_t(d.current_layer) >= d.layers.size())
        return false;
    const auto& l = d.layers[std::size_t(d.current_layer)];
    const auto* p = d.active_plane();
    if (!r.owner_enabled || l.opaque || !l.common.flags[1] || !p || p->opaque || p->raster || !p->common.flags[1])
        return false;
    if (r.operation == VectorFillMenuOperation::ChangeGray)
        return ((paint_owner(l.family) && (paint(p->family) || line(p->family))) ||
                (line_owner(l.family) && (p->family == 0x21210001 || p->family == 0x21220001))) &&
               p->common.opacity_mode != 4;
    if (!paint_owner(l.family) || !paint(p->family))
        return false;
    if (r.operation != VectorFillMenuOperation::Fill || p->family != 0x22100001)
        return false;
    return (r.app_flags & 1) ? s.state != SelectionLayerState::Cleared : p->common.flags[3] != 0;
}
std::uint64_t vector_fill_menu_color(std::uint64_t color, int mode, VectorFillMenuOperation op) {
    if (op == VectorFillMenuOperation::ChangeGray)
        return color | 0xffff000000000000ull;
    if (op != VectorFillMenuOperation::Fill)
        throw std::invalid_argument("Unknown vector Fill menu operation");
    if (mode != 4)
        return color;
    const auto y = (4897ull * std::uint16_t(color) + 9611ull * std::uint16_t(color >> 16) +
                    1876ull * std::uint16_t(color >> 32)) >>
                   14;
    return 0xffff000000000000ull | y | (y << 16) | (y << 32);
}
static VectorFillMenuResult apply_with_witness_work(DocumentData& d, const VectorFillMenuRequest& request,
                                                    const RegionSelection& selection,
                                                    const std::optional<FrozenVectorToolSelection>& supplied,
                                                    std::stop_token stop, std::uint64_t witness_storage,
                                                    std::uint64_t witness_work) {
    try {
        poll(stop);
        if (!can_apply_vector_fill_menu(d, request, selection))
            throw std::invalid_argument("Fill/ChangeGray native menu query rejects current target/scope");
        VectorFillMenuResult result;
        result.handled = result.accepted = true;
        const auto work = work_rectangle(d, selection);
        if ((request.app_flags & 1) && !intersects_owner(d, selection, work))
            return result;
        Resources r;
        r.storage = witness_storage;
        r.work = witness_work;
        metadata(d, r, nullptr, stop, request.operation == VectorFillMenuOperation::Fill);
        if ((supplied || line_target(d)) && !witness_work)
            reserve_mask_witness(selection, r, stop);
        auto packet = prepare_selection(d, request, selection, supplied, stop);
        if (line_target(d))
            return apply_line_gray(d, request, selection, r, stop);
        const auto* native =
            packet ? &vector_selection_detail::reserve_vector_tool_selection(*packet, r.storage, r.work, stop)
                   : nullptr;
        if (native &&
            (!native->available() || vector_material_detail::PaintLists(native->owner().planes[0]).ids[0].empty()))
            return result;
        auto stage = prepare(d, r, stop);
        auto& a = stage.archive;
        auto& owner = stage.owner;
        const auto plane = std::size_t(owner.current_plane);
        const auto color =
            vector_fill_menu_color(request.color, owner.planes[plane].common.opacity_mode, request.operation);
        const bool gray = request.operation == VectorFillMenuOperation::ChangeGray;
        {
            Editor e(a.base, &a, owner, vector_graph_detail::BorderOwnerTag{}, r.wire, r.nodes, r.refs, r.storage,
                     r.work, stop);
            Integrator c(e);
            if (native) {
                vector_fill_menu_detail::TransferResult copied;
                if (gray)
                    copied = vector_fill_menu_detail::transfer(c, native->archive(), native->owner(),
                                                               native->selected_regions(), native->origin(), {});
                else {
                    // 5F0240 whole0 mutates its private selection Paint Faces,
                    // then supplies the sole actual Paint0->target mapping.
                    const auto scratch_bytes = scratch_reservation(native->archive(), native->owner(), r, stop);
                    auto scratch = native->archive();
                    auto scratch_owner = native->owner();
                    Resources sr;
                    sr.storage = r.storage;
                    sr.work = r.work;
                    sr.wire = scratch_bytes;
                    counts(scratch, scratch_owner, sr);
                    Editor se(scratch.base, &scratch, scratch_owner, vector_graph_detail::BorderOwnerTag{}, sr.wire,
                              sr.nodes, sr.refs, sr.storage, sr.work, stop);
                    Integrator sc(se);
                    vector_material_detail::PaintLists list(scratch_owner.planes[0]);
                    for (int id : list.ids[0]) {
                        se.budget.charge();
                        (void)sc.replace_face_solid(id, color, false);
                    }
                    sc.publish();
                    r.storage = sr.storage;
                    r.work = sr.work;
                    copied = vector_fill_menu_detail::transfer(c, scratch, scratch_owner, native->selected_regions(),
                                                               native->origin(), {{0, plane}});
                }
                result.context_dirty = copied.converter_dirty;
                if (gray) {
                    for (int region : copied.selected_regions) {
                        e.budget.charge();
                        const auto value = e.value(a.regions, region);
                        for (int id : value.faces)
                            if (c.face_planes().at(id) == plane) {
                                (void)c.replace_face_solid(id, color, true);
                                vector_graph_detail::unite(result.changed_bounds, value.outer.archived_bounds);
                                result.performed = true;
                                break;
                            }
                    }
                } else {
                    // Fill success reports translated selection work bounds,
                    // separately from the converter transaction context.
                    const auto raw = [](std::int64_t n) {
                        if (std::abs(n) > 134217727)
                            throw std::invalid_argument("Fill work rectangle exceeds bounded raw domain");
                        return int(n);
                    };
                    result.changed_bounds = {
                        raw((std::int64_t(work.x) + native->origin()[0] - owner.common.x) * 16),
                        raw((std::int64_t(work.y) + native->origin()[1] - owner.common.y) * 16),
                        raw((std::int64_t(work.x) + work.width + native->origin()[0] - owner.common.x) * 16),
                        raw((std::int64_t(work.y) + work.height + native->origin()[1] - owner.common.y) * 16)};
                    result.performed = true;
                }
                // One caller materializer; its context joins copy+70 into
                // transaction+3C even when no Face/color write was performed.
                vector_graph_detail::unite(result.context_dirty, c.materialize_regions(copied.selected_regions));
            } else {
                vector_material_detail::PaintLists list(owner.planes[plane]);
                const bool force = gray && ((request.app_flags & 1) || !owner.planes[plane].common.flags[3]);
                for (int id : list.ids[0]) {
                    e.budget.charge();
                    const auto face = e.value(a.faces, id);
                    if (!force && !(face.flags & 0x10000))
                        continue;
                    (void)c.replace_face_solid(id, color, gray);
                    vector_graph_detail::unite(result.changed_bounds,
                                               e.value(a.regions, face.region).outer.archived_bounds);
                    result.performed = true;
                }
                result.context_dirty = result.changed_bounds;
            }
            c.publish();
        }
        store_vector_paint_archive(owner, a);
        const auto& before = d.layers[std::size_t(d.current_layer)];
        result.storage_changed = owner.specific != before.specific ||
                                 owner.runtime_vector_high_water != before.runtime_vector_high_water ||
                                 !vector_runtime_detail::face_colors_equal(owner, before);
        for (std::size_t i = 0; i < owner.planes.size(); ++i)
            result.storage_changed |= owner.planes[i].specific != before.planes[i].specific;
        result.dirty = result.performed ? redraw(result.changed_bounds) : Rect{};
        // Equal-color native writes still own damage/history; consumer checks
        // cannot be skipped only because encoded storage stayed equal.
        vector_tool_output_detail::admit_output(owner, &a, r.storage, r.work, stop,
                                                request.operation == VectorFillMenuOperation::Fill);
        poll(stop);
        d.layers[std::size_t(d.current_layer)] = std::move(owner);
        return result;
    } catch (const std::exception& error) {
        return failure(stop, error);
    }
}
VectorFillMenuResult apply_vector_fill_menu(DocumentData& d, const VectorFillMenuRequest& request,
                                            const RegionSelection& selection,
                                            const std::optional<FrozenVectorToolSelection>& supplied,
                                            std::stop_token stop) {
    return apply_with_witness_work(d, request, selection, supplied, stop, 0, 0);
}
VectorFillMenuSession::VectorFillMenuSession(Document& d, VectorFillMenuRequest request)
    : document_(&d), target_(d.data.active_plane()), selection_(d.region_selection), request_(request),
      generation_(d.state_generation()), selection_generation_(d.region_selection_generation()) {
    if (d.has_floating_selection() || d.has_frame_move() || d.has_vanishing_point_move() ||
        d.has_floating_transform() || !can_apply_vector_fill_menu(d.data, request, d.region_selection))
        throw std::invalid_argument("Fill menu requires settled admitted native target");
    Resources r;
    metadata(d.data, r, nullptr, {}, request.operation == VectorFillMenuOperation::Fill);
    reserve_witness_work(d.data, selection_, r, {});
    Resources prefix;
    if (spatial(request, selection_) && !line_target(d.data))
        prefix = reserve_producer_prefix(d.data, selection_, r, {});
    immutable_selection_ = selection_;
    if (selection_.mask)
        immutable_selection_.mask = std::make_shared<const BinaryMask>(*selection_.mask);
    captured_ = modal_detail::frozen(d.data, {});
    if (!current())
        throw std::invalid_argument("Fill menu source changed during capture");
    packet_ = prepare_selection(d.data, request, selection_, {}, {});
    r.storage -= prefix.storage;
    r.work -= prefix.work;
    if (packet_)
        (void)vector_selection_detail::reserve_vector_tool_selection(*packet_, r.storage, r.work);
    if (!current())
        throw std::invalid_argument("Fill menu source changed during selection preparation");
}
VectorFillMenuSession::VectorFillMenuSession(Document& d, VectorFillMenuRequest request,
                                             FrozenVectorToolSelection packet)
    : document_(&d), target_(d.data.active_plane()), selection_(d.region_selection), request_(request),
      generation_(d.state_generation()), selection_generation_(d.region_selection_generation()) {
    if (d.has_floating_selection() || d.has_frame_move() || d.has_vanishing_point_move() ||
        d.has_floating_transform() || !can_apply_vector_fill_menu(d.data, request, d.region_selection))
        throw std::invalid_argument("Fill menu requires settled admitted native target");
    Resources r;
    metadata(d.data, r, spatial(request, selection_) ? &packet : nullptr, {},
             request.operation == VectorFillMenuOperation::Fill);
    reserve_witness_work(d.data, selection_, r, {});
    packet_ = prepare_selection(d.data, request, selection_, packet, {});
    immutable_selection_ = selection_;
    if (selection_.mask)
        immutable_selection_.mask = std::make_shared<const BinaryMask>(*selection_.mask);
    captured_ = modal_detail::frozen(d.data, {});
    if (!current())
        throw std::invalid_argument("Fill menu source changed during capture");
}
bool VectorFillMenuSession::current() const noexcept {
    if (!document_ || document_->state_generation() != generation_ ||
        document_->region_selection_generation() != selection_generation_ || document_->has_floating_selection() ||
        document_->has_frame_move() || document_->has_vanishing_point_move() || document_->has_floating_transform() ||
        document_->data.active_plane() != target_ || document_->data.current_layer != captured_.current_layer ||
        document_->data.layers.size() != captured_.layers.size() || document_->region_selection != selection_ ||
        !can_apply_vector_fill_menu(document_->data, request_, document_->region_selection))
        return false;
    return modal_detail::data_same(document_->data, captured_) &&
           modal_detail::selection_same(immutable_selection_, document_->region_selection) &&
           (!packet_ || packet_current(*packet_, document_->region_selection));
}
void VectorFillMenuSession::cancel() noexcept {
    terminal_ = true;
    document_ = nullptr;
    target_ = nullptr;
    captured_ = DocumentData{};
    selection_ = {};
    immutable_selection_ = {};
    packet_.reset();
}
VectorFillMenuResult VectorFillMenuSession::reject(const char* error, bool stale) {
    cancel();
    VectorFillMenuResult r;
    r.error = error;
    r.stale = stale;
    return r;
}
VectorFillMenuResult VectorFillMenuSession::finish(std::stop_token stop) {
    struct Cleanup {
        VectorFillMenuSession& s;
        ~Cleanup() { s.cancel(); }
    } cleanup{*this};
    bool publication_stale{};
    try {
        if (terminal_)
            return reject("Fill menu session has ended");
        if (!current())
            return reject("Fill menu captured source changed", true);
        poll(stop);
        Resources r;
        metadata(document_->data, r, packet_ ? &*packet_ : nullptr, stop,
                 request_.operation == VectorFillMenuOperation::Fill);
        Resources witness;
        reserve_witness_work(document_->data, selection_, witness, stop);
        Budget{r.work, stop}.charge(witness.work);
        charge(r.storage, witness.storage, max_storage, "Fill immutable witness staging size overflow");
        auto candidate = document_->data;
        const auto& actual_selection = line_target(candidate) ? immutable_selection_ : selection_;
        auto result = apply_with_witness_work(candidate, request_, actual_selection, packet_, stop, witness.storage,
                                              witness.work);
        if (!result.accepted) {
            result.stale |= !current();
            return result;
        }
        result.document_damage =
            translated(result.dirty, captured_.layers[std::size_t(captured_.current_layer)].common);
        if (!current())
            return reject("Fill menu source changed before publication", true);
        poll(stop);
        if (positive(result.context_dirty)) {
            const auto r = result.context_dirty;
            document_->publish_vector_tool_content(
                std::move(candidate), request_.operation == VectorFillMenuOperation::Fill ? "Fill" : "ChangeGray",
                generation_, [&] { return current(); }, std::array<std::int32_t, 4>{r.left, r.top, r.right, r.bottom},
                stop);
            result.history_recorded = true;
        } else if (result.storage_changed)
            document_->publish_prepared_without_history(std::move(candidate), generation_, stop);
        return result;
    } catch (const std::exception& error) {
        auto r = failure(stop, error);
        r.stale = publication_stale || !current();
        return r;
    }
}
VectorFillMenuResult execute_vector_fill_menu(Document& d, const VectorFillMenuRequest& r, std::stop_token stop) {
    try {
        poll(stop);
        VectorFillMenuSession s(d, r);
        return s.finish(stop);
    } catch (const std::exception& e) {
        return failure(stop, e);
    }
}
VectorFillMenuResult execute_vector_fill_menu(Document& d, const VectorFillMenuRequest& r,
                                              const FrozenVectorToolSelection& p, std::stop_token stop) {
    try {
        poll(stop);
        VectorFillMenuSession s(d, r, p);
        return s.finish(stop);
    } catch (const std::exception& e) {
        return failure(stop, e);
    }
}
}  // namespace retas
