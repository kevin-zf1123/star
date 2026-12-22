#include "../canvas/raster/witness_buffer.hpp"
#include "retas/capacity.hpp"
#include "retas/line_color.hpp"
#include "retas/numeric.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../vector/vector_material_edit.hpp"
#include "../vector/geometry/vector_region_probe.hpp"
#include "../vector/edit/vector_line_color_cut.hpp"
#include "../vector/edit/vector_line_color_face_cut.hpp"
#include "shape_document_capture.hpp"
#include "../vector/vector_tool_output_admission.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

namespace retas {
namespace {
using vector_material_detail::charge;
using vector_material_detail::poll;
constexpr std::uint64_t max_bytes = retas::capacity::bytes, max_work = retas::capacity::counter;
std::array<std::uint64_t, 5> generations(const Document& d) {
    return {d.state_generation(), d.region_selection_generation(), d.floating_selection_generation(),
            d.grid_generation(), d.guide_generation()};
}
bool settled(const Document& d) {
    return !d.has_floating_selection() && !d.has_floating_transform() && !d.has_frame_move() &&
           !d.has_vanishing_point_move();
}
struct InitialTarget {
    const Plane* plane;
    int layer_index, plane_index, width, height, depth;
    std::uint32_t owner_family, plane_family;
    std::uint64_t dpi, owner_dpi, plane_dpi;
    std::array<std::int32_t, 5> owner_flags, plane_flags;
    std::array<std::optional<std::int32_t>, 12> high;
    int owner_mode, plane_mode;
    std::shared_ptr<const std::map<std::int32_t, std::uint64_t>> face_colors;
    explicit InitialTarget(const DocumentData& d) : plane(d.active_plane()), layer_index(d.current_layer) {
        if (layer_index < 0 || layer_index >= int(d.layers.size()) || !plane)
            throw std::invalid_argument("LCOL has no current plane");
        const auto& l = d.layers[std::size_t(layer_index)];
        plane_index = l.current_plane;
        width = l.common.width;
        height = l.common.height;
        depth = l.common.depth;
        owner_family = l.family;
        plane_family = plane->family;
        dpi = std::bit_cast<std::uint64_t>(d.base.dpi);
        owner_dpi = std::bit_cast<std::uint64_t>(l.common.resolution);
        plane_dpi = std::bit_cast<std::uint64_t>(plane->common.resolution);
        owner_flags = l.common.flags;
        plane_flags = plane->common.flags;
        high = l.runtime_vector_high_water;
        face_colors = l.runtime_vector_face_colors;
        owner_mode = l.common.opacity_mode;
        plane_mode = plane->common.opacity_mode;
    }
    bool current(const DocumentData& d) const {
        if (d.current_layer != layer_index || layer_index < 0 || layer_index >= int(d.layers.size()) ||
            d.active_plane() != plane)
            return false;
        const auto& l = d.layers[std::size_t(layer_index)];
        return l.current_plane == plane_index && l.family == owner_family && plane->family == plane_family &&
               l.common.width == width && l.common.height == height && l.common.depth == depth &&
               std::bit_cast<std::uint64_t>(d.base.dpi) == dpi &&
               std::bit_cast<std::uint64_t>(l.common.resolution) == owner_dpi &&
               std::bit_cast<std::uint64_t>(plane->common.resolution) == plane_dpi && l.common.flags == owner_flags &&
               plane->common.flags == plane_flags && l.runtime_vector_high_water == high &&
               l.runtime_vector_face_colors == face_colors && l.common.opacity_mode == owner_mode &&
               plane->common.opacity_mode == plane_mode;
    }
};
bool line_tag(std::uint32_t tag) {
    return tag == 0x21110001 || tag == 0x21120001 || tag == 0x21210001;
}
bool face_tag(std::uint32_t tag) {
    return tag == 0x22100001 || tag == 0x22100002;
}
bool paint_owner(std::uint32_t tag) {
    return tag == 0x21200000 || tag == 0x20800000;
}
bool line_owner(std::uint32_t tag) {
    return tag == 0x22100000 || tag == 0x24400000 || tag == 0x20000200;
}
// Capture native color/style records and their physical order before copying BODY.
// Opaque suffix bytes use the subsequent complete owned artwork witness.
// Public callers still serialize source ownership for the entire synchronous
// call: this bounded robustness check is not a lock, structural reentry guard
// or general pre-copy raw-byte/ABA detector.
struct InitialColorWitness {
    struct Record {
        int kind, id, region_or_count;
        std::uint32_t flags_or_width;
        std::uint64_t color;
        int material;
        std::array<int, 4> bounds;
        bool operator==(const Record&) const = default;
    };
    WitnessBuffer<Record, 4096> records;
    WitnessBuffer<std::pair<int, int>, 8192> members;
    WitnessBuffer<std::uint64_t, 4096> lists;
    WitnessBuffer<int, 8192> order;
    std::array<int, 12> high{};
    WitnessBuffer<std::pair<int, std::uint32_t>, 4096> base_order;
    std::array<std::size_t, 5> base_counts{};
    std::size_t record_count{}, member_count{}, list_count{}, order_count{}, high_count{}, base_count{};
    explicit InitialColorWitness(const Layer& owner) { (void)inspect(owner, false); }
    std::uint64_t bytes() const {
        return record_count * sizeof(Record) + member_count * 8 + list_count * 8 + order_count * 4 + high_count * 4 +
               base_count * 8 + sizeof(base_counts);
    }
    bool matches(const Layer& owner) {
        try {
            return inspect(owner, true);
        } catch (const std::exception&) {
            return false;
        }
    }
    bool inspect(const Layer& owner, bool compare) {
        if (owner.planes.size() > retas::capacity::count)
            throw std::length_error("LCOL early plane witness count overflow");
        std::uint64_t wire = owner.specific.size();
        for (const auto& p : owner.planes)
            charge(wire, p.specific.size(), retas::capacity::section, "LCOL wire size overflow");
        if (wire > retas::capacity::section)
            throw std::length_error("LCOL wire size overflow");
        std::size_t nr{}, nm{}, nl{}, no{}, nh{};
        const auto header = [&](Reader r) {
            for (int i = 0; i < 6; ++i) {
                const auto v = r.i32();
                if (compare) {
                    if (nh >= high_count || v != high[nh])
                        return false;
                } else
                    high[nh] = v;
                ++nh;
            }
            return true;
        };
        const auto record = [&](const Record& v) {
            if (compare) {
                if (nr >= record_count || v != records[nr])
                    return false;
            } else
                records.push_back(v);
            ++nr;
            return true;
        };
        const auto list = [&](std::uint64_t v) {
            if (compare) {
                if (nl >= list_count || v != lists[nl])
                    return false;
            } else
                lists.push_back(v);
            ++nl;
            return true;
        };
        Reader outer(owner.specific);
        const bool paint = paint_owner(owner.family);
        auto core = paint ? outer.section() : outer;
        if (!header(core.section()))
            return false;
        if (paint && !header(core.section()))
            return false;
        auto base = core.section();
        std::size_t nb{};
        for (std::size_t i = 0; i < 5; ++i) {
            auto pool = base.section();
            std::size_t n{};
            while (pool.remaining()) {
                const int id = pool.i32();
                const auto r = pool.section();
                const std::pair marker{id, std::uint32_t(r.remaining())};
                if (compare) {
                    if (nb >= base_count || marker != base_order[nb])
                        return false;
                } else
                    base_order.push_back(marker);
                ++nb;
                ++n;
            }
            if (compare) {
                if (n != base_counts[i])
                    return false;
            } else
                base_counts[i] = n;
        }
        if (compare && nb != base_count)
            return false;
        auto line_pool = base.section();
        while (line_pool.remaining()) {
            const int id = line_pool.i32();
            auto r = line_pool.section();
            const int n = r.i32();
            r.require_count(n, 8, retas::capacity::count);

            for (int i = 0; i < n; ++i) {
                const std::pair v{r.i32(), r.i32()};
                if (compare) {
                    if (nm >= member_count || v != members[nm])
                        return false;
                } else
                    members.push_back(v);
                ++nm;
            }
            Record v{0, id, n, r.u32(), r.u64(), -1, {}};
            for (auto& b : v.bounds)
                b = r.i32();
            if (!record(v))
                return false;
        }
        if (paint) {
            auto body = core.section();
            (void)body.section();
            (void)body.section();
            auto pool = body.section();
            while (pool.remaining()) {
                const int id = pool.i32();
                auto r = pool.section();
                Record v{1, id, r.i32(), r.u32(), 0, -1, {}};
                const auto kind = v.flags_or_width & 15;
                if (kind == 1)
                    v.color = r.u64();
                else if (kind == 2 || kind == 4)
                    v.material = r.i32();
                if (!record(v))
                    return false;
            }
        }
        for (std::size_t i = 0; i < owner.planes.size(); ++i) {
            const auto& p = owner.planes[i];
            const bool face = face_tag(p.family);
            if (!face && !line_tag(p.family) && p.family != 0x21220001)
                continue;
            if (!list((std::uint64_t(i) << 32) | p.family))
                return false;
            Reader r(p.specific);
            if (p.family == 0x21210001 || p.family == 0x21220001) {
                (void)r.section();
                r = r.section();
            }
            for (int j = 0; j < (face ? 3 : 1); ++j) {
                const int n = r.i32();
                r.require_count(n, 4, retas::capacity::count);
                if (!list((std::uint64_t(j) << 32) | std::uint32_t(n)))
                    return false;

                for (int k = 0; k < n; ++k) {
                    const int id = r.i32();
                    if (compare) {
                        if (no >= order_count || id != order[no])
                            return false;
                    } else
                        order.push_back(id);
                    ++no;
                }
            }
        }
        if (compare)
            return nr == record_count && nm == member_count && nl == list_count && no == order_count &&
                   nh == high_count;
        record_count = nr;
        member_count = nm;
        list_count = nl;
        order_count = no;
        high_count = nh;
        base_count = nb;
        return true;
    }
};
static_assert(sizeof(InitialColorWitness) < 384 * 1024);
int integer(std::int64_t n) {
    if (n < std::numeric_limits<int>::min() || n > std::numeric_limits<int>::max())
        throw std::invalid_argument("LCOL scope/damage exceeds signed32 domain");
    return int(n);
}
void unite(VectorBounds& a, VectorBounds b) {
    if (b.left >= b.right || b.top >= b.bottom)
        return;
    if (a.left >= a.right || a.top >= a.bottom) {
        a = b;
        return;
    }
    a = {std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom)};
}
Rect damage(VectorBounds b) {
    const auto l = std::int64_t(b.left / 16) - 2, t = std::int64_t(b.top / 16) - 2, r = std::int64_t(b.right / 16) + 2,
               d = std::int64_t(b.bottom / 16) + 2;
    return {integer(l), integer(t), integer(r - l), integer(d - t)};
}
std::uint64_t color64(Pixel c) {
    return std::uint64_t(c.r) | (std::uint64_t(c.g) << 16) | (std::uint64_t(c.b) << 32) | 0xffff000000000000ull;
}
template <class T> auto index(std::vector<VectorPoolRecord<T>>& pool) {
    std::map<int, T*> out;
    for (auto& r : pool)
        out.emplace(r.index, &r.value);
    return out;
}
void graph_counts(const VectorLineArchive& a, const VectorPaintArchive* paint, std::uint64_t& nodes,
                  std::uint64_t& refs) {
    nodes = a.vertices.size() + a.scales.size() + a.subcurves.size() + a.models.size() + a.crosspoints.size() +
            a.lines.size();
    for (const auto& r : a.vertices)
        refs += r.value.subcurves.size();
    for (const auto& r : a.subcurves)
        refs += r.value.scales.size();
    for (const auto& r : a.models)
        refs += r.value.subcurves.size() + std::ranges::count_if(r.value.crosspoints, [](int id) { return id >= 0; });
    for (const auto& r : a.lines)
        refs += r.value.members.size();
    if (paint) {
        nodes += paint->loops.size() + paint->regions.size() + paint->faces.size() + paint->gradnodes.size() +
                 paint->gradations.size() + paint->textures.size();
        for (const auto& r : paint->loops)
            refs += r.value.members.size();
        for (const auto& r : paint->regions)
            refs += r.value.outer.members.size() + r.value.holes.size() + r.value.faces.size();
        refs += paint->border.vertices.size() + paint->border.models.size() + paint->border.regions.size();
    }
}
// Native host gates plus the modern persistent Document consumer profile.
// All siblings participate, even hidden/empty planes. This preflight allocates
// nothing and must precede both direct geometry and execute source capture.
void admit_color_metadata(const DocumentData& data) {
    const auto& original = data.layers.at(std::size_t(data.current_layer));
    const auto* active = data.active_plane();
    if (original.opaque || (!paint_owner(original.family) && !line_owner(original.family)) ||
        !original.common.flags[1] || original.common.flags[0] || !active || active->opaque || active->raster ||
        !active->common.flags[1] || active->common.opacity_mode == 4 ||
        (!line_tag(active->family) && !face_tag(active->family)) ||
        (!paint_owner(original.family) && face_tag(active->family)))
        throw std::invalid_argument("Unsupported current-plane native LCOL target");
    const auto& common = original.common;
    if (common.width <= 0 || common.height <= 0 || common.width > retas::capacity::extent ||
        common.height > retas::capacity::extent || (common.depth != 32 && common.depth != 64) ||
        !std::isfinite(data.base.dpi) || data.base.dpi <= 0 || !std::isfinite(common.resolution) ||
        common.resolution <= 0 || active->common.resolution != numeric_detail::binary64(common.resolution * 16) ||
        active->common.width || active->common.height || active->common.depth)
        throw std::invalid_argument("LCOL requires bounded native16x vector owner");
    if (original.planes.size() > retas::capacity::count)
        throw std::length_error("LCOL plane count count overflow");
    vector_tool_output_detail::admit_metadata(original);
    if (paint_owner(original.family))
        for (const auto& p : original.planes) {
            const bool supported = line_tag(p.family) || p.family == 0x21220001 || face_tag(p.family);
            if (!supported || p.opaque || p.raster || p.common.width || p.common.height || p.common.depth ||
                p.common.resolution != numeric_detail::binary64(common.resolution * 16))
                throw std::invalid_argument("LCOL Paint/Select siblings require native same-DPI16x consumer metadata");
        }
}
LineColorToolResult vector_color(DocumentData& data, Pixel color, const LineColorSettings& settings,
                                 const std::optional<Rect>& bounds, const BinaryMask* mask, std::stop_token stop,
                                 std::uint64_t capture_storage = 0, std::uint64_t capture_work = 0) {
    auto& original = data.layers.at(std::size_t(data.current_layer));
    admit_color_metadata(data);
    const auto& common = original.common;
    std::uint64_t wire = original.specific.size(), work = capture_work, storage = capture_storage, nodes{}, refs{};
    for (const auto& p : original.planes)
        charge(wire, p.specific.size(), retas::capacity::section, "LCOL wire size overflow");
    if (wire > retas::capacity::section)
        throw std::length_error("LCOL wire size overflow");
    charge(storage, 16 * wire + 4096 * 512, max_bytes, "LCOL storage overflow");
    charge(work, 8 * wire, max_work, "LCOL parse work overflow");
    const Rect region = bounds.value_or(Rect{0, 0, common.width, common.height});
    if (region.width < 0 || region.height < 0)
        throw std::invalid_argument("Invalid LCOL work rectangle");
    if (mask && (mask->width() != common.width || mask->height() != common.height))
        throw std::invalid_argument("LCOL mask must match owner pixel dimensions");
    const vector_probe_detail::Budget budget{work, stop};
    const auto raw = [](std::int64_t n) { return integer(n * 16); };
    auto scope = mask ? vector_probe_detail::Scope::masked(*mask, 16, {0, 0}, region, budget)
                      : vector_probe_detail::Scope::rectangle({raw(region.x), raw(region.y),
                                                               raw(std::int64_t(region.x) + region.width),
                                                               raw(std::int64_t(region.y) + region.height)});
    poll(stop);
    std::optional<VectorPaintArchive> paint;
    VectorLineArchive base;
    if (paint_owner(original.family))
        paint = decode_vector_paint_archive(original);
    else
        base = decode_vector_line_archive(original);
    auto& a = paint ? paint->base : base;
    graph_counts(a, paint ? &*paint : nullptr, nodes, refs);
    auto layer = original;
    auto& plane = layer.planes.at(std::size_t(layer.current_plane));
    const auto effective = color64(color);
    LineColorToolResult result;
    VectorBounds dirty{};
    if (line_tag(plane.family)) {
        charge(work, 4 * wire, max_work, "LCOL line ownership work overflow");
        const auto selected = validated_vector_plane_line_references(original, std::size_t(original.current_plane));
        charge(refs, selected.size(), retas::capacity::counter, "LCOL plane references overflow");
        if (settings.whole_vector) {
            vector_probe_detail::Graph graph(a, budget);
            auto lines = index(a.lines);
            for (auto id : selected) {
                poll(stop);
                auto& line = *lines.at(id);
                if (!graph.line_matches(line, scope, false, budget))
                    continue;
                if (line.color != effective)
                    ++result.changed_records;
                line.color = effective;
                unite(dirty, line.archived_bounds);
                result.performed = true;
            }
        } else {
            const auto cut =
                vector_color_detail::cut_lines(a, paint ? &*paint : nullptr, layer, std::size_t(layer.current_plane),
                                               selected, scope, wire, nodes, refs, storage, work, stop);
            auto lines = index(a.lines);
            dirty = cut.dirty;
            result.storage_changed = cut.topology_changed;
            for (auto id : cut.selected) {
                auto& line = *lines.at(id);
                if (line.color != effective)
                    ++result.changed_records;
                line.color = effective;
                unite(dirty, line.archived_bounds);
                result.performed = true;
            }
        }
    } else {
        if (!settings.whole_vector) {
            const auto cut = vector_color_detail::cut_faces(*paint, layer, std::size_t(layer.current_plane), effective,
                                                            scope, wire, nodes, refs, storage, work, stop);
            dirty = cut.dirty;
            result.performed = cut.performed;
            result.storage_changed = cut.topology_changed;
            result.changed_records = cut.changed_records;
        } else {
            auto faces = index(paint->faces);
            std::set<int> owned_faces, owned_gradients, owned_textures;
            for (const auto& p : original.planes)
                if (face_tag(p.family)) {
                    vector_material_detail::PaintLists lists(p);
                    for (std::size_t i = 0; i < 3; ++i) {
                        charge(refs, lists.ids[i].size(), retas::capacity::counter,
                               "LCOL paint plane references overflow");
                        auto& owned = i == 0 ? owned_faces : i == 1 ? owned_gradients : owned_textures;
                        for (auto id : lists.ids[i]) {
                            budget.charge();
                            if (id < 0 || !owned.insert(id).second)
                                throw std::invalid_argument("LCOL paint plane has competing list ownership");
                            if (i == 0 && !faces.contains(id))
                                throw std::invalid_argument("LCOL paint plane has a dead Face");
                        }
                    }
                }
            vector_material_detail::PaintLists lists(plane);
            vector_material_detail::MaterialDetach materials{*paint, lists, layer, nodes, refs, storage,
                                                             work,   stop,  {},    {},    false};
            vector_probe_detail::PaintGraph graph(*paint, budget);
            for (auto id : lists.ids[0]) {
                poll(stop);
                auto& face = *faces.at(id);
                const auto found = graph.regions.find(face.region);
                if (found == graph.regions.end())
                    throw std::invalid_argument("LCOL Face has no live Region");
                const auto& r = *found->second;
                if (mask && paint->border.common.resolution != numeric_detail::binary64(common.resolution * 16))
                    throw std::invalid_argument("LCOL Region mask requires same-DPI16x topology owner");
                if (!graph.matches(r, scope, false, paint->border.common.resolution, storage, budget))
                    continue;
                auto value = effective;
                const auto old_flags = face.flags;
                const auto old_material = face.material;
                const auto old_color = face.color;
                if ((face.flags & 1) && (face.flags & 15) != 1)
                    throw std::invalid_argument("LCOL cannot recover color from an opaque Face tag");
                if (face.flags & 1)
                    value = (effective & 0x0000ffffffffffffull) | (face.color & 0xffff000000000000ull);
                else {
                    materials.detach(id, face);
                    face.flags = (face.flags & 0xfffffff1u) | 1;
                }
                face.color = value;
                if (face.color != old_color || face.flags != old_flags || face.material != old_material)
                    ++result.changed_records;
                unite(dirty, r.outer.archived_bounds);
                result.performed = true;
            }
            if (materials.plane_changed)
                lists.publish(plane);
        }
    }
    poll(stop);
    if (result.performed || result.storage_changed) {
        if (paint)
            store_vector_paint_archive(layer, *paint);
        else
            layer.specific = encode_vector_line_archive(a);
        std::uint64_t output_wire = layer.specific.size();
        for (const auto& p : layer.planes)
            charge(output_wire, p.specific.size(), retas::capacity::section, "LCOL output wire size overflow");
        if (output_wire > retas::capacity::section)
            throw std::length_error("LCOL output wire size overflow");
    }
    // A successful no-op is also a CLI output candidate. Admit every private
    // result, including equal-color, storage-only and empty-damage paths.
    // Projection may consume private texture leaves after encoding; do not
    // encode paint again. Persistent layer bytes stay unchanged until success.
    vector_tool_output_detail::admit_output(layer, paint ? &*paint : nullptr, storage, work, stop);
    if (result.performed || result.storage_changed) {
        result.storage_changed = result.storage_changed || result.changed_records != 0;
        poll(stop);
        original = std::move(layer);
    }
    if (dirty.left < dirty.right && dirty.top < dirty.bottom)
        result.dirty = damage(dirty);
    return result;
}
}  // namespace
LineColorToolResult apply_line_color_tool(DocumentData& data, Pixel color, const LineColorSettings& settings,
                                          const std::optional<Rect>& bounds, const BinaryMask* mask,
                                          std::stop_token stop) {
    LineColorToolResult result;
    try {
        poll(stop);
        if (data.current_layer < 0 || data.current_layer >= int(data.layers.size()) || !data.active_plane())
            throw std::invalid_argument("LCOL has no current plane");
        if ((data.active_plane()->family & 0xf0000000u) == 0x20000000u)
            return vector_color(data, color, settings, bounds, mask, stop);
        throw std::invalid_argument(
            "This LCOL document packet requires a vector target; raster recoloring uses the separate raster API");
    } catch (const std::exception& e) {
        result = {};
        if (stop.stop_requested())
            result.cancelled = true;
        else {
            result.handled = false;
            result.error = e.what();
        }
        return result;
    }
}
LineColorToolResult execute_line_color_tool(Document& document, Pixel color, const LineColorSettings& settings,
                                            const std::optional<Rect>& bounds, const BinaryMask* mask,
                                            std::stop_token stop) {
    LineColorToolResult result;
    try {
        poll(stop);
        if (!settled(document))
            throw std::invalid_argument("LCOL requires settled document sessions");
        const InitialTarget target(document.data);
        admit_color_metadata(document.data);
        const auto epoch = generations(document);
        const auto selection = document.region_selection;
        const auto selection_mask_generation = selection.mask ? selection.mask->mutation_generation() : 0;
        const auto mask_generation = mask ? mask->mutation_generation() : 0;
        const auto parameters = settings;
        const auto rectangle = bounds;
        std::optional<InitialColorWitness> initial_colors;
        if ((paint_owner(document.data.layers[std::size_t(target.layer_index)].family) ||
             line_owner(document.data.layers[std::size_t(target.layer_index)].family)) &&
            (line_tag(target.plane_family) || face_tag(target.plane_family)))
            initial_colors.emplace(document.data.layers[std::size_t(target.layer_index)]);
        // Count distinct physical backing, not the logical raster footprint or
        // repeated aliases. This ledger continues into the geometry worker.
        auto costs = shape_capture_detail::raster_costs(document.data);
        charge(costs.storage, sizeof(initial_colors), max_bytes, "LCOL initial native witness storage overflow");
        if (initial_colors)
            charge(costs.work, 4 * initial_colors->bytes(), max_work, "LCOL initial native witness work overflow");
        charge(costs.work, 2 * costs.shared_references * costs.shared_references, max_work,
               "LCOL witness comparison work overflow");
        if (mask) {
            const auto w = mask->width(), h = mask->height();
            if (w < 0 || h < 0 || w > retas::capacity::extent || h > retas::capacity::extent)
                throw std::length_error("LCOL captured mask dimensions overflow");
            const auto bytes = sizeof(BinaryMask) + ((std::uint64_t(w) + 31) / 32) * std::uint64_t(h) * 4 +
                               ((std::uint64_t(w) + 255) / 256) * ((std::uint64_t(h) + 255) / 256);
            charge(costs.storage, bytes, max_bytes, "LCOL immutable mask storage overflow");
            charge(costs.work, bytes, max_work, "LCOL immutable mask work overflow");
        }
        std::vector<shape_capture_detail::Pair> pairs(std::size_t(costs.shared_references));
        std::map<const Bytes*, std::shared_ptr<Bytes>> clones;
        auto captured = shape_capture_detail::raster_frozen(document.data, clones);
        poll(stop);
        // Freeze artwork before the explicit geometry mask; mask epochs were
        // captured before either producer, so edits in both directions reject.
        std::optional<BinaryMask> frozen_mask;
        if (mask)
            frozen_mask.emplace(*mask);
        poll(stop);
        const auto current = [&] {
            if (!settled(document) || generations(document) != epoch || !target.current(document.data) ||
                document.region_selection != selection ||
                (selection.mask && selection.mask->mutation_generation() != selection_mask_generation) ||
                (mask && mask->mutation_generation() != mask_generation) ||
                (initial_colors && !initial_colors->matches(document.data.layers[std::size_t(target.layer_index)])))
                return false;
            return shape_capture_detail::Comparison{pairs, 0, 0, costs.bytes}.data(document.data, captured);
        };
        if (!current())
            throw std::runtime_error("LCOL source or selection changed during capture");
        // The candidate keeps unedited live raster backing and original/save
        // references. Only the immutable witness owns private backing clones.
        auto candidate = document.data;
        if ((candidate.active_plane()->family & 0xf0000000u) != 0x20000000u)
            throw std::invalid_argument(
                "This LCOL document packet requires a vector target; raster recoloring uses the separate raster API");
        result = vector_color(candidate, color, parameters, rectangle, frozen_mask ? &*frozen_mask : nullptr, stop,
                              costs.storage, costs.work);
        poll(stop);
        if (!current())
            throw std::runtime_error("LCOL source or selection changed during preparation");
        // 5830F0 invokes604460 after every vector worker. History is gated by
        // its nonempty saved damage, independently of color acceptance.
        const bool capture = result.dirty.width > 0 && result.dirty.height > 0;
        if (capture) {
            static_assert(std::is_nothrow_move_constructible_v<DocumentData>);
            static_assert(std::is_nothrow_move_assignable_v<DocumentData>);
            std::optional<DocumentData> stale_live;
            try {
                document.transact(
                    "Line color",
                    [&](DocumentData& live) {
                        // Rollback/history preparation may reenter the actual live
                        // document. Retain that newer value across automatic rollback.
                        if (!current()) {
                            stale_live.emplace(std::move(live));
                            throw std::runtime_error("LCOL source or selection changed before publication");
                        }
                        poll(stop);
                        std::swap(live, candidate);
                    },
                    HistorySelection::PreserveCurrent, stop);
            } catch (...) {
                if (stale_live)
                    document.data = std::move(*stale_live);
                throw;
            }
            result.history_recorded = true;
        } else if (result.storage_changed)
            document.publish_prepared_without_history(std::move(candidate), epoch[0], stop);
        return result;
    } catch (const std::exception& e) {
        result = {};
        if (stop.stop_requested())
            result.cancelled = true;
        else {
            result.handled = false;
            result.error = e.what();
        }
        return result;
    }
}
}  // namespace retas
