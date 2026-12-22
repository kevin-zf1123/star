#include "retas/capacity.hpp"
#include "retas/vector_clear_menu.hpp"
#include "vector_clear_menu_driver.hpp"
#include "vector_grouped_face_delete.hpp"
#include "vector_fill_boundary.hpp"
#include "vector_joint_region.hpp"
#include "../vector_paint_graph_input.hpp"
#include "../vector_tool_output_admission.hpp"
#include "../vector_tool_selection_binding.hpp"
#include "vector_pure_line_clear.hpp"
#include "vector_pure_fullplane_clear.hpp"
#include "vector_pure_contained_clear.hpp"
#include "vector_pure_marked_trim_clear.hpp"
#include "vector_combined_clear.hpp"
#include "../vector_native_mask_scope.hpp"
#include "vector_line_fullplane_reset.hpp"
#include "vector_ordinary_vert_clear.hpp"
#include "../../document/vector_document_geometry.hpp"
#include "../../document/modal_document_guard.hpp"
#include "retas/vector_color_metadata.hpp"
#include <bit>
#include <cmath>
#include <optional>
#include <map>
#include <type_traits>
namespace retas {
namespace {
using namespace vector_graph_detail;
using vector_material_detail::charge;
bool paint(unsigned f) {
    return f == 0x22100001 || f == 0x22100002;
}
bool pure(unsigned f) {
    return f == 0x21110001 || f == 0x21120001;
}
bool vert(unsigned f) {
    return f == 0x21210001 || f == 0x21220001;
}
bool vert_owner(unsigned f) {
    return f == 0x22100000 || f == 0x24400000 || f == 0x20000200;
}
bool vert_target(const DocumentData& d) {
    return d.current_layer >= 0 && d.current_layer < int(d.layers.size()) &&
           vert_owner(d.layers[std::size_t(d.current_layer)].family);
}
bool select_target(const DocumentData& d) {
    return d.current_layer >= 0 && d.current_layer < int(d.layers.size()) &&
           d.layers[std::size_t(d.current_layer)].family == 0x20800000;
}
bool temp_pure_target(const DocumentData& d) {
    return d.current_layer >= 0 && d.current_layer < int(d.layers.size()) &&
           d.layers[std::size_t(d.current_layer)].family == 0x20000200 && d.active_plane() &&
           pure(d.active_plane()->family);
}
bool temp_pure_full_target(const DocumentData& d, const RegionSelection& s) {
    return s.state == SelectionLayerState::FullPlane && vert_target(d) &&
           d.layers[std::size_t(d.current_layer)].family == 0x20000200 &&
           std::ranges::any_of(d.layers[std::size_t(d.current_layer)].planes,
                               [](const Plane& p) { return pure(p.family); });
}
bool temp_mixed_target(const DocumentData& d) {
    return vert_target(d) && d.layers[std::size_t(d.current_layer)].family == 0x20000200 &&
           std::ranges::any_of(d.layers[std::size_t(d.current_layer)].planes,
                               [](const Plane& p) { return pure(p.family); });
}
bool actual_line_target(const DocumentData& d) {
    return vert_target(d) || select_target(d);
}
bool line_route(const VectorClearMenuOptions& o) {
    return (o.application_flags & 0x100) && !(o.application_flags & 0x200);
}
bool combined_route(const VectorClearMenuOptions& o) {
    return (o.application_flags & 0x300) == 0x300;
}
void poll(std::stop_token stop) {
    vector_material_detail::poll(stop);
}
bool settled(const Document& d) {
    return !d.has_floating_selection() && !d.has_floating_transform() && !d.has_frame_move() &&
           !d.has_vanishing_point_move();
}
bool same_length(const Length& a, const Length& b) {
    return a.unit == b.unit && std::bit_cast<std::uint64_t>(a.value) == std::bit_cast<std::uint64_t>(b.value) &&
           std::bit_cast<std::uint64_t>(a.reference) == std::bit_cast<std::uint64_t>(b.reference);
}
bool same_common(const CommonElement& a, const CommonElement& b) {
    return a.width == b.width && a.height == b.height && a.depth == b.depth &&
           std::bit_cast<std::uint64_t>(a.resolution) == std::bit_cast<std::uint64_t>(b.resolution) &&
           a.name == b.name && a.flags == b.flags && a.color == b.color && a.x == b.x && a.y == b.y &&
           same_length(a.position[0], b.position[0]) && same_length(a.position[1], b.position[1]) &&
           a.opacity == b.opacity && a.opacity_mode == b.opacity_mode && a.field_14 == b.field_14 &&
           a.suffix == b.suffix;
}
bool same_owner(const Layer& a, const Layer& b) {
    if (a.opaque != b.opaque || a.family != b.family || !same_common(a.common, b.common) || a.specific != b.specific ||
        a.suffix != b.suffix || a.plane_suffix != b.plane_suffix || a.opaque_record != b.opaque_record ||
        a.current_plane != b.current_plane || a.planes.size() != b.planes.size() ||
        a.runtime_vector_high_water != b.runtime_vector_high_water || !vector_runtime_detail::face_colors_equal(a, b))
        return false;
    for (std::size_t i = 0; i < a.planes.size(); ++i) {
        const auto& p = a.planes[i];
        const auto& q = b.planes[i];
        if (p.opaque != q.opaque || p.family != q.family || !same_common(p.common, q.common) ||
            p.specific != q.specific || p.suffix != q.suffix || p.opaque_record != q.opaque_record ||
            p.raster.has_value() != q.raster.has_value())
            return false;
    }
    return true;
}
bool same_mask(const BinaryMask& a, const BinaryMask& b) {
    if (a.width() != b.width() || a.height() != b.height())
        return false;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x)
            if (a.test(x, y) != b.test(x, y))
                return false;
    for (int y = 0; y < (a.height() + 255) / 256; ++y)
        for (int x = 0; x < (a.width() + 255) / 256; ++x)
            if (a.block_present(x, y) != b.block_present(x, y))
                return false;
    return true;
}
// Borrow the six-pool framing before any owner/document clone. H and opaque
// tails are not records; count serialized reference occurrences, not IDs.
void vert_graph_prefix(const Layer& owner, std::uint64_t& work, std::stop_token stop) {
    vector_probe_detail::Budget budget{work, stop};
    std::uint64_t records{}, refs{};
    const auto list = [&](Reader& r, std::size_t stride) {
        budget.charge();
        const auto n = r.i32();
        r.require_count(n, stride, retas::capacity::count);
        charge(refs, std::uint64_t(n), retas::capacity::counter, "Clear source references overflow");
        (void)r.take(std::size_t(n) * stride);
    };
    Reader outer(owner.specific);
    (void)outer.section();
    auto base = outer.section();
    for (unsigned kind = 0; kind < 6; ++kind) {
        auto pool = base.section();
        while (pool.remaining()) {
            budget.charge();
            charge(records, 1, retas::capacity::counter, "Clear source records overflow");
            (void)pool.i32();
            auto body = pool.section();
            if (kind == 0) {
                (void)body.take(8);
                list(body, 4);
            } else if (kind == 2) {
                (void)body.take(20);
                list(body, 4);
            } else if (kind == 3) {
                list(body, 4);
                (void)body.take(56);
                for (int i = 0; i < 2; ++i)
                    if (body.i32() >= 0)
                        charge(refs, 1, retas::capacity::counter, "Clear source references overflow");
            } else if (kind == 5)
                list(body, 8);
        }
    }
    for (const auto& child : owner.planes) {
        budget.charge();
        Reader plane(child.specific);
        if (pure(child.family))
            list(plane, 4);
        else if (vert(child.family)) {
            auto topology = plane.section();
            list(topology, 4);
            list(topology, 4);
            auto lines = plane.section();
            list(lines, 4);
        }
    }
}
void reserve(const DocumentData& d, const RegionSelection& selection, std::uint64_t& storage, std::uint64_t& work,
             std::stop_token stop = {}) {
    vector_joint_region_detail::reserve_capture(d, storage);
    const auto& l = d.layers.at(std::size_t(d.current_layer));
    std::uint64_t wire = l.specific.size();
    for (const auto& p : l.planes)
        wire += p.specific.size();
    charge(work, 8 * wire, retas::capacity::counter, "Clear parse work limit");
    if (vert_owner(l.family))
        vert_graph_prefix(l, work, stop);
    else
        vector_paint_input_detail::admit_graph_prefix(l, work, stop);
    if (selection.mask) {
        const auto w = selection.mask->width(), h = selection.mask->height();
        if (w < 0 || h < 0 || w > retas::capacity::extent || h > retas::capacity::extent ||
            std::uint64_t(w) * h > retas::capacity::pixels)
            throw std::length_error("Clear captured mask work limit");
        const auto width = std::uint64_t(w), height = std::uint64_t(h);
        charge(storage, 2 * (((width + 31) / 32) * height * 4 + ((width + 255) / 256) * ((height + 255) / 256)),
               retas::capacity::bytes, "Clear mask snapshot storage limit");
        charge(work, 3 * width * height + 4 * ((width + 31) / 32) * height, retas::capacity::counter,
               "Clear mask snapshot work limit");
    }
}
Rect damage(VectorBounds b, const CommonElement& c) {
    if (b.left >= b.right || b.top >= b.bottom)
        return {};
    const auto floor = [](int n) { return n >= 0 ? n / 16 : -int((-(std::int64_t)n + 15) / 16); };
    const auto l = std::int64_t(floor(b.left)) + c.x, t = std::int64_t(floor(b.top)) + c.y,
               r = std::int64_t(floor(b.right)) + 1 + c.x, z = std::int64_t(floor(b.bottom)) + 1 + c.y;
    return {integer(double(l)), integer(double(t)), integer(double(r - l)), integer(double(z - t))};
}
void graph_counts(const VectorPaintArchive& a, const Layer& l, std::uint64_t& nodes, std::uint64_t& refs) {
    nodes = a.base.vertices.size() + a.base.scales.size() + a.base.subcurves.size() + a.base.models.size() +
            a.base.crosspoints.size() + a.base.lines.size() + a.loops.size() + a.regions.size() + a.faces.size() +
            a.gradnodes.size() + a.gradations.size() + a.textures.size();
    refs = a.border.vertices.size() + a.border.models.size() + a.border.regions.size();
    for (const auto& v : a.base.vertices)
        refs += v.value.subcurves.size();
    for (const auto& s : a.base.subcurves)
        refs += s.value.scales.size();
    for (const auto& m : a.base.models)
        refs += m.value.subcurves.size() + std::ranges::count_if(m.value.crosspoints, [](int id) { return id >= 0; });
    for (const auto& line : a.base.lines)
        refs += line.value.members.size();
    for (const auto& r : a.regions)
        refs += r.value.outer.members.size() + r.value.holes.size() + r.value.faces.size();
    for (const auto& loop : a.loops)
        refs += loop.value.members.size();
    for (const auto& p : l.planes) {
        if (pure(p.family) || vert(p.family)) {
            refs += vector_line_plane_references(p).size();
            if (vert(p.family)) {
                const auto topology = vector_line_plane_topology(p);
                refs += topology.vertices.size() + topology.models.size();
            }
        } else {
            vector_material_detail::PaintLists list(p);
            for (const auto& ids : list.ids)
                refs += ids.size();
        }
    }
}
struct Resources {
    std::uint64_t storage{}, work{}, nodes{}, refs{};
};
using NativeSelection = vector_selection_detail::FrozenNativeSelection;
struct CaptureStale : std::runtime_error {
    using std::runtime_error::runtime_error;
};
void reserve_witness_work(const DocumentData& d, Resources& r, std::stop_token stop) {
    std::uint64_t bytes{};
    modal_detail::data_charge(d, bytes);
    vector_probe_detail::Budget{r.work, stop}.charge(6 * bytes);
}
bool spatial(const VectorClearMenuOptions& o, const RegionSelection& s) {
    return (o.application_flags & 1) && int(s.state) >= 2;
}
bool scope_capture(const DocumentData& d, const VectorClearMenuOptions& o, const RegionSelection& s) {
    return spatial(o, s) || actual_line_target(d) || line_route(o) || combined_route(o);
}
bool coarse_miss(const DocumentData& d, const VectorClearMenuOptions& o, const RegionSelection& s) {
    if (!(o.application_flags & 1) || s.state == SelectionLayerState::Cleared)
        return false;
    const auto& c = d.layers.at(std::size_t(d.current_layer)).common;
    const auto x = std::int64_t(c.x) - s.origin[0], y = std::int64_t(c.y) - s.origin[1];
    const auto& r = s.bounds;
    // 66E730 uses four strict integer edge comparisons, even for an internal
    // zero-width/height logical box. Conversion of that box can still be NULL.
    return !(std::int64_t(r.x) < x + c.width && std::int64_t(r.x) + r.width > x && std::int64_t(r.y) < y + c.height &&
             std::int64_t(r.y) + r.height > y);
}
void target_metadata(const DocumentData& d, const VectorClearMenuOptions& options, const RegionSelection& selection,
                     bool driver = false) {
    const auto& l = d.layers.at(std::size_t(d.current_layer));
    const auto& c = l.common;
    if ((c.depth != 32 && c.depth != 64) || c.width <= 0 || c.height <= 0 || c.width > retas::capacity::extent ||
        c.height > retas::capacity::extent || !std::isfinite(d.base.dpi) || d.base.dpi <= 0 ||
        !std::isfinite(c.resolution) || c.resolution <= 0)
        throw std::invalid_argument("Clear requires bounded native16x32/64 Paint owner");
    vector_tool_output_detail::admit_metadata(l, vector_tool_output_detail::PaintProfile::LineSelection);
    for (const auto& p : l.planes)
        if ((temp_mixed_target(d)   ? (!pure(p.family) && !vert(p.family))
             : vert_owner(l.family) ? !vert(p.family)
                                    : (!paint(p.family) && !pure(p.family) && !(driver && vert(p.family)))) ||
            p.opaque || p.raster || p.common.width || p.common.height || p.common.depth ||
            p.common.resolution != numeric_detail::binary64(c.resolution * 16))
            throw std::invalid_argument("Clear requires native same-DPI vector sibling metadata");
    if (temp_mixed_target(d) && selection.state != SelectionLayerState::FullPlane)
        for (const auto& p : l.planes) {
            if (pure(p.family) && p.common.flags[1] && p.common.flags[2] &&
                ((options.application_flags & 1) || p.common.flags[3])) {
                Reader list(p.specific);
                if (list.i32() != 0)
                    throw std::invalid_argument(
                        "NonFull Temp Clear cannot consume Pure geometry through native parent+3E8");
            }
        }
}
void charge_mask_scan(const BinaryMask& mask, Resources& r, std::stop_token stop) {
    const auto w = std::uint64_t(mask.width()), h = std::uint64_t(mask.height());
    vector_probe_detail::Budget{r.work, stop}.charge(w * h + ((w + 255) / 256) * ((h + 255) / 256));
}
void native_grid(const NativeSelection& native, const DocumentData& d, const RegionSelection& s) {
    (void)d;
    if (native.bypass() || native.origin() != s.origin || !std::isfinite(native.owner().common.resolution) ||
        native.owner().common.resolution <= 0 ||
        native.archive().border.common.resolution != numeric_detail::binary64(native.owner().common.resolution * 16))
        throw std::invalid_argument("Clear selection packet differs from original selection origin/raw16 grid");
}
bool packet_current(const FrozenVectorToolSelection* packet, const RegionSelection& s) {
    if (!packet)
        return true;
    const auto& frozen = packet->source_snapshot();
    return packet->matches_source(s) && bool(frozen.mask) == bool(s.mask) &&
           (!frozen.mask || same_mask(*frozen.mask, *s.mask));
}
std::optional<NativeSelection> reserve_native(const DocumentData& d, const VectorClearMenuOptions& o,
                                              const RegionSelection& original, const FrozenVectorToolSelection* packet,
                                              Resources& r, std::stop_token stop) {
    if (actual_line_target(d)) {
        if (packet)
            throw std::invalid_argument("Generic Line Clear does not consume a Paint indication packet");
        return {};
    }
    if (line_route(o)) {
        if (packet)
            throw std::invalid_argument("Pure-Line Clear uses actual raster scope, not a Paint indication packet");
        return {};
    }
    if (!spatial(o, original))
        return {};
    if (packet) {
        if (!packet->matches_source(original) || packet->bypass())
            throw std::invalid_argument("Clear frozen packet differs from ORIGINAL selection identity");
        if (original.mask)
            for (int i = 0; i < 3; ++i)
                charge_mask_scan(*original.mask, r, stop);
        if (!packet_current(packet, original))
            throw std::invalid_argument("Clear frozen packet differs from actual immutable mask bits/blocks");
        const auto& native = vector_selection_detail::reserve_vector_tool_selection(*packet, r.storage, r.work, stop);
        native_grid(native, d, original);
        return native;
    }
    if (original.state == SelectionLayerState::VectorIndicated)
        throw std::invalid_argument("Clear state4 requires actual frozen208 cache");
    const auto& c = d.layers.at(std::size_t(d.current_layer)).common;
    const auto bytes = std::uint64_t(c.name.size()) + c.suffix.size();
    if (bytes > retas::capacity::section)
        throw std::length_error("Clear selection common metadata limit");
    charge(r.storage, 4 * bytes + 4 * sizeof(CommonElement), retas::capacity::bytes,
           "Clear shared selection Common storage limit");
    vector_probe_detail::Budget{r.work, stop}.charge(4 * bytes + 4 * sizeof(CommonElement));
    return {};
}
std::optional<NativeSelection> prepare_native(const DocumentData& d, const VectorClearMenuOptions& o,
                                              const RegionSelection& frozen, std::optional<NativeSelection> native,
                                              Resources& r, std::stop_token stop) {
    if (!actual_line_target(d) && !line_route(o) && spatial(o, frozen) && !native) {
        auto common = d.layers.at(std::size_t(d.current_layer)).common;
        common.resolution = d.base.dpi;
        common.width = d.base.width();
        common.height = d.base.height();
        native = vector_selection_detail::prepare(frozen, common, selection_carrier_dpi(frozen, d.base.dpi), r.storage,
                                                  {r.work, stop});
    }
    return native;
}
Scope pure_scope(const RegionSelection& s, const CommonElement& owner, double dpi, Budget budget) {
    const int state = int(s.state);
    if (state < 2 || state > 4 || s.bounds.width < 0 || s.bounds.height < 0)
        throw std::invalid_argument("Pure-Line Clear requires valid actual spatial selection");
    const auto raw = [](std::int64_t n) {
        if (n < -134217727 / 16 || n > 134217727 / 16)
            throw std::invalid_argument("Pure-Line Clear scope exceeds bounded raw domain");
        return int(n * 16);
    };
    const auto dx = std::int64_t(s.origin[0]) - owner.x, dy = std::int64_t(s.origin[1]) - owner.y;
    if (state == 2) {
        const auto& b = s.bounds;
        return Scope::rectangle({raw(std::int64_t(b.x) + dx), raw(std::int64_t(b.y) + dy),
                                 raw(std::int64_t(b.x) + b.width + dx), raw(std::int64_t(b.y) + b.height + dy)});
    }
    if (!s.mask)
        throw std::invalid_argument("Pure-Line Clear requires actual state3/4 raster backing");
    return vector_menu_scope_detail::selection(s, {dx, dy}, s.bounds, dpi, selection_carrier_dpi(s, dpi), budget);
}
// 646B00/545800 retire LC slots and clear MC.line, without a Border editor.
VectorClearMenuResult reset_generic_pure_lines(VectorLineArchive& a, Layer& layer,
                                               const VectorClearMenuOptions& options, Resources& r,
                                               std::stop_token stop, std::optional<std::size_t> only = {}) {
    vector_probe_detail::Budget budget{r.work, stop};
    budget.charge();
    std::uint64_t wire = layer.specific.size();
    for (const auto& p : layer.planes)
        charge(wire, p.specific.size(), retas::capacity::section, "Pure Full Clear input wire limit");
    charge(r.storage, 128 * (r.nodes + r.refs + layer.planes.size() + 1) + 8 * wire, retas::capacity::bytes,
           "Pure Full Clear staging storage limit");
    const auto value = [&](auto& pool, int id) -> auto& {
        budget.charge(pool.size());
        const auto at = std::ranges::find(pool, id, [](const auto& record) { return record.index; });
        if (at == pool.end())
            throw std::invalid_argument("Pure Full Clear has a dead pool reference");
        return at->value;
    };
    struct Target {
        std::size_t plane;
        std::vector<int> lines;
        Bytes tail;
    };
    std::vector<Target> targets;
    std::set<int> owned;
    std::uint64_t released_refs{}, released_lines{};
    for (std::size_t i = 0; i < layer.planes.size(); ++i) {
        budget.charge();
        const auto& p = layer.planes[i];
        if (!pure(p.family))
            continue;
        Reader reader(p.specific);
        auto ids = OwnerLists::read(reader);
        const bool selected = (!only || i == *only) && p.common.flags[1] && p.common.flags[2] &&
                              ((options.application_flags & 1) || p.common.flags[3]);
        for (int id : ids) {
            if (!owned.insert(id).second)
                throw std::invalid_argument("Pure Full Clear has competing LC owners");
            const auto& line = value(a.lines, id);
            for (auto member : line.members) {
                budget.charge();
                if (value(a.models, member.model).line != id)
                    throw std::invalid_argument("Pure Full Clear has a stale MC backlink");
            }
            if (selected) {
                released_refs += line.members.size() + 1;
                ++released_lines;
            }
        }
        if (selected)
            targets.push_back({i, std::move(ids), reader.rest()});
    }
    if (released_refs > r.refs || released_lines > r.nodes)
        throw std::invalid_argument("Pure Full Clear release accounting underflow");
    VectorClearMenuResult out;
    out.performed = !targets.empty();
    std::optional<vector_material_detail::VectorSlots> slots;
    for (const auto& target : targets) {
        for (int id : target.lines) {
            const auto& line = value(a.lines, id);
            unite(out.immediate_dirty, line.archived_bounds);
            for (auto member : line.members) {
                budget.charge();
                value(a.models, member.model).line = -1;
            }
            r.refs -= line.members.size() + 1;
            if (!slots)
                slots.emplace(a.lines, r.work, stop, layer.runtime_vector_high_water[5]);
            slots->release(id);
            budget.charge(a.lines.size());
            a.lines.erase(std::ranges::find(a.lines, id, &VectorPoolRecord<VectorLine>::index));
            --r.nodes;
            ++out.erased_lines;
            a.high_water[5] = slots->high;
            layer.runtime_vector_high_water[5] = slots->high;
        }
        Writer w;
        OwnerLists::write(w, {});
        w.raw(target.tail);
        layer.planes[target.plane].specific = std::move(w.data);
    }
    if (slots) {
        budget.charge(32 * a.lines.size());
        std::ranges::sort(a.lines, {}, &VectorPoolRecord<VectorLine>::index);
    }
    poll(stop);
    return out;
}
// 66E730 generic Full1 uses646B00; nonFull marked Whole uses5DA9F0.
// Select208 never enables the Paint212 marking/materializer prelude.
VectorClearMenuResult clear_select_lines(VectorPaintArchive& a, Layer& layer, const VectorClearMenuOptions& options,
                                         bool full, Resources& r, std::stop_token stop,
                                         std::optional<std::size_t> only = {}) {
    if (full)
        return reset_generic_pure_lines(a.base, layer, options, r, stop, only);
    vector_probe_detail::Budget budget{r.work, stop};
    std::uint64_t wire = layer.specific.size();
    for (const auto& p : layer.planes)
        charge(wire, p.specific.size(), retas::capacity::section, "Select Clear input wire limit");
    charge(r.storage, 128 * (r.nodes + r.refs + layer.planes.size() + 1) + 8 * wire, retas::capacity::bytes,
           "Select Pure-Line Clear staging storage limit");
    Editor e(a.base, &a, layer, BorderOwnerTag{}, wire, r.nodes, r.refs, r.storage, r.work, stop);
    struct Target {
        std::size_t plane;
        std::vector<int> lines;
        Bytes tail;
    };
    std::vector<Target> targets;
    std::set<int> owners, accepted;
    std::uint64_t released_refs{}, released_lines{};
    for (std::size_t i = 0; i < layer.planes.size(); ++i) {
        budget.charge();
        const auto& p = layer.planes[i];
        if (!pure(p.family))
            continue;
        Reader reader(p.specific);
        auto ids = OwnerLists::read(reader);
        const bool selected = (!only || i == *only) && p.common.flags[1] && p.common.flags[2] &&
                              ((options.application_flags & 1) || p.common.flags[3]);
        for (int id : ids) {
            budget.charge(32);
            if (!owners.insert(id).second)
                throw std::invalid_argument("Select Clear competing Pure-Line owner");
            const auto& line = e.line(id);
            bool marked{};
            for (auto member : line.members) {
                budget.charge(32);
                const auto& model = e.model(member.model);
                if (model.line != id)
                    throw std::invalid_argument("Select Clear stale LC member backlink");
                marked |= bool(model.flags & 0x10000u);
            }
            if (selected && (full || marked)) {
                accepted.insert(id);
                released_refs += line.members.size() + 1;
                ++released_lines;
                // 5DACA2 reads both side Loops before the soft release, even
                // though208 never consumes the pending tree in a materializer.
                if (!full)
                    for (auto member : line.members)
                        for (unsigned side = 0; side < 2; ++side) {
                            budget.charge(32);
                            const auto& m = e.model(member.model);
                            if (m.targets[side] < 0 || m.target_kinds[side] < 0 || m.target_kinds[side] > 1)
                                throw std::invalid_argument("Select marked Whole requires complete side ownership");
                            const auto& loop = m.target_kinds[side] ? e.value(a.regions, m.targets[side]).outer
                                                                    : e.value(a.loops, m.targets[side]);
                            if (loop.region >= 0)
                                (void)e.value(a.regions, loop.region);
                        }
            }
        }
        if (selected)
            targets.push_back({i, std::move(ids), reader.rest()});
    }
    if (released_refs > r.refs || released_lines > r.nodes)
        throw std::invalid_argument("Select Clear release accounting underflow");
    VectorClearMenuResult out;
    out.performed = full ? !targets.empty() : !accepted.empty();
    for (const auto& target : targets) {
        std::vector<int> remaining;
        remaining.reserve(target.lines.size());
        for (int id : target.lines) {
            budget.charge(32);
            if (!accepted.contains(id)) {
                remaining.push_back(id);
                continue;
            }
            const auto line = e.line(id);
            unite(out.immediate_dirty, line.archived_bounds);
            for (auto member : line.members) {
                budget.charge();
                e.model(member.model).line = -1;
            }
            r.refs -= line.members.size() + 1;
            e.erase(a.base.lines, 5, id);
            ++out.erased_lines;
        }
        Writer w;
        OwnerLists::write(w, remaining);
        w.raw(target.tail);
        layer.planes[target.plane].specific = std::move(w.data);
    }
    if (!full)
        out.context_dirty = out.immediate_dirty;
    poll(stop);
    return out;
}
VectorClearMenuResult mixed_line_stage(VectorPaintArchive& a, Layer& layer, const VectorClearMenuOptions& options,
                                       const RegionSelection& selection, Resources& r, std::stop_token stop,
                                       bool prelude, double document_dpi) {
    VectorClearMenuResult result;
    const bool full = selection.state == SelectionLayerState::FullPlane, marks = !(options.application_flags & 1);
    Budget budget{r.work, stop};
    const auto scope =
        !full && int(selection.state) >= 2 ? pure_scope(selection, layer.common, document_dpi, budget) : Scope{};
    std::uint64_t wire = layer.specific.size();
    for (const auto& p : layer.planes)
        charge(wire, p.specific.size(), retas::capacity::section, "Mixed Clear input wire limit");
    std::vector<int> pending;
    for (std::size_t plane = 0; plane < layer.planes.size(); ++plane) {
        const auto& child = layer.planes[plane];
        budget.charge();
        if (!child.common.flags[1] || !child.common.flags[2] || (!pure(child.family) && !vert(child.family)))
            continue;
        if (prelude) {
            if (child.common.flags[0] == 1)
                continue;
        } else if (marks && !child.common.flags[3])
            continue;
        if (vert(child.family)) {
            if (full) {
                Editor e(a.base, nullptr, layer, plane, wire, r.nodes, r.refs, r.storage, r.work, stop);
                const auto reset = vector_clear_detail::reset_full_plane(e, plane, &a);
                result.performed |= reset.performed;
                result.erased_lines += reset.erased_lines;
                unite(result.context_dirty, reset.context);
            } else {
                const auto part = vector_clear_detail::clear_ordinary_vert_lines(
                    a.base, layer, {plane}, scope, marks, options.application_flags, wire, r.nodes, r.refs, r.storage,
                    r.work, stop, &a);
                result.performed |= part.performed;
                result.erased_lines += part.erased_lines;
                unite(result.immediate_dirty, part.changed);
                unite(result.context_dirty, part.context);
            }
            result.history_required |=
                full || (scope.bounds.left < scope.bounds.right && scope.bounds.top < scope.bounds.bottom);
        } else if (!prelude && (full || (layer.family == 0x20800000u && !(options.application_flags & 0x11)))) {
            const auto part = clear_select_lines(a, layer, options, full, r, stop, plane);
            result.performed |= part.performed;
            result.erased_lines += part.erased_lines;
            unite(result.immediate_dirty, part.immediate_dirty);
            unite(result.context_dirty, part.context_dirty);
        } else {
            const auto part = marks && (options.application_flags & 0x10)
                                  ? vector_clear_detail::clear_pure_marked_trim_lines(a, layer, {plane}, wire, r.nodes,
                                                                                      r.refs, r.storage, r.work, stop,
                                                                                      prelude ? &pending : nullptr)
                              : !marks && (options.application_flags & 4) && layer.family == 0x21200000u
                                  ? vector_clear_detail::clear_contained_pure_lines(a, layer, {plane}, scope, wire,
                                                                                    r.nodes, r.refs, r.storage, r.work,
                                                                                    stop, prelude ? &pending : nullptr)
                                  : vector_clear_detail::clear_pure_lines(
                                        a, layer, {plane}, scope, marks, wire, r.nodes, r.refs, r.storage, r.work, stop,
                                        !marks && (options.application_flags & 4), prelude ? &pending : nullptr);
            result.performed |= part.performed;
            result.erased_lines += part.erased_lines;
            unite(result.immediate_dirty, part.changed);
            unite(result.context_dirty, part.context);
        }
    }
    if (prelude) {
        Editor e(a.base, &a, layer, BorderOwnerTag{}, wire, r.nodes, r.refs, r.storage, r.work, stop);
        vector_boundary_detail::Integrator context(e);
        unite(result.context_dirty, context.materialize_regions(pending, nullptr, true));
        context.publish();
        result.history_required = true;
    }
    return result;
}
VectorClearMenuResult admitted_apply(DocumentData& d, const VectorClearMenuOptions& options, const RegionSelection& s,
                                     const std::optional<NativeSelection>& native, Resources& r, std::stop_token stop,
                                     bool generic_paint = false, std::map<int, int>* parents = nullptr) {
    if (temp_pure_full_target(d, s)) {
        if (s.state != SelectionLayerState::FullPlane)
            throw std::invalid_argument("Temp Pure Clear requires FullPlane selection");
        const auto index = std::size_t(d.current_layer);
        const auto& original = d.layers[index];
        auto layer = original;
        vector_geometry_detail::validate(layer, r.storage, r.work, stop);
        auto a = decode_vector_line_archive(layer);
        r.nodes = a.vertices.size() + a.scales.size() + a.subcurves.size() + a.models.size() + a.crosspoints.size() +
                  a.lines.size();
        r.refs = 0;
        for (const auto& v : a.vertices)
            r.refs += v.value.subcurves.size();
        for (const auto& sc : a.subcurves)
            r.refs += sc.value.scales.size();
        for (const auto& m : a.models)
            r.refs +=
                m.value.subcurves.size() + std::ranges::count_if(m.value.crosspoints, [](int id) { return id >= 0; });
        for (const auto& line : a.lines)
            r.refs += line.value.members.size();
        for (std::size_t i = 0; i < layer.planes.size(); ++i) {
            vector_probe_detail::Budget{r.work, stop}.charge(4 * original.specific.size());
            r.refs += validated_vector_plane_line_references(original, i).size();
            if (vert(original.planes[i].family)) {
                vector_probe_detail::Budget{r.work, stop}.charge(original.planes[i].specific.size());
                const auto topology = vector_line_plane_topology(original.planes[i]);
                r.refs += topology.vertices.size() + topology.models.size();
            }
        }
        VectorClearMenuResult result;
        std::uint64_t input_wire = layer.specific.size();
        for (const auto& p : layer.planes)
            input_wire += p.specific.size();
        // 66E730 walks physical child order. Only Vert children enter44D560;
        // Pure soft resets are observable storage changes outside that history.
        const bool selected_vert = std::ranges::any_of(layer.planes, [&](const Plane& p) {
            return vert(p.family) && p.common.flags[1] && p.common.flags[2] &&
                   ((options.application_flags & 1) || p.common.flags[3]);
        });
        if (!selected_vert)
            result = reset_generic_pure_lines(a, layer, options, r, stop);
        else
            for (std::size_t i = 0; i < layer.planes.size(); ++i) {
                const auto& p = layer.planes[i];
                if (!p.common.flags[1] || !p.common.flags[2] ||
                    (!(options.application_flags & 1) && !p.common.flags[3]))
                    continue;
                if (pure(p.family)) {
                    const auto reset = reset_generic_pure_lines(a, layer, options, r, stop, i);
                    result.performed |= reset.performed;
                    result.erased_lines += reset.erased_lines;
                    unite(result.immediate_dirty, reset.immediate_dirty);
                } else {
                    Editor e(a, nullptr, layer, i, input_wire, r.nodes, r.refs, r.storage, r.work, stop);
                    const auto reset = vector_clear_detail::reset_full_plane(e, i);
                    result.performed |= reset.performed;
                    result.erased_lines += reset.erased_lines;
                    unite(result.context_dirty, reset.context);
                    result.history_required = true;
                }
            }
        auto b = result.immediate_dirty;
        unite(b, result.context_dirty);
        const auto& c = original.common;
        if (b.left < b.right && b.top < b.bottom) {
            const auto l = std::int64_t(b.left / 16) + c.x, t = std::int64_t(b.top / 16) + c.y,
                       z = std::int64_t(b.bottom / 16) + c.y, right = std::int64_t(b.right / 16) + 1 + c.x;
            result.document_damage = {integer(double(l)), integer(double(t)), integer(double(right - l)),
                                      integer(double(z - t))};
        }
        layer.specific = encode_vector_line_archive(a);
        std::uint64_t output = layer.specific.size();
        for (const auto& p : layer.planes)
            charge(output, p.specific.size(), retas::capacity::section, "Temp Pure Clear encoded wire limit");
        charge(output, 0, retas::capacity::section, "Temp Pure Clear encoded wire limit");
        result.storage_changed = !same_owner(layer, original);
        vector_tool_output_detail::admit_output(layer, nullptr, r.storage, r.work, stop);
        poll(stop);
        d.layers[index] = std::move(layer);
        return result;
    }
    if (vert_target(d)) {
        poll(stop);
        VectorClearMenuResult result;
        const auto index = std::size_t(d.current_layer);
        const auto& original = d.layers[index];
        const auto& c = original.common;
        auto layer = original;
        vector_geometry_detail::validate(layer, r.storage, r.work, stop);
        auto a = decode_vector_line_archive(layer);
        r.nodes = a.vertices.size() + a.scales.size() + a.subcurves.size() + a.models.size() + a.crosspoints.size() +
                  a.lines.size();
        r.refs = 0;
        for (const auto& v : a.vertices)
            r.refs += v.value.subcurves.size();
        for (const auto& sc : a.subcurves)
            r.refs += sc.value.scales.size();
        for (const auto& m : a.models)
            r.refs +=
                m.value.subcurves.size() + std::ranges::count_if(m.value.crosspoints, [](int id) { return id >= 0; });
        for (const auto& line : a.lines)
            r.refs += line.value.members.size();
        for (const auto& p : layer.planes) {
            const auto owner = vector_line_plane_topology(p);
            r.refs += owner.vertices.size() + owner.models.size() + owner.lines.size();
        }

        vector_probe_detail::Budget budget{r.work, stop};
        const auto scope = int(s.state) >= 2 ? pure_scope(s, c, d.base.dpi, budget) : Scope{};
        std::vector<std::size_t> planes;
        for (std::size_t i = 0; i < layer.planes.size(); ++i) {
            budget.charge();
            const auto& p = layer.planes[i];
            if (vert(p.family) && p.common.flags[1] && p.common.flags[2] &&
                ((options.application_flags & 1) || p.common.flags[3]))
                planes.push_back(i);
        }
        const bool full = s.state == SelectionLayerState::FullPlane;
        result.history_required =
            !planes.empty() &&
            (full || (scope.bounds.left < scope.bounds.right && scope.bounds.top < scope.bounds.bottom));
        std::uint64_t wire = layer.specific.size();
        for (const auto& p : layer.planes)
            wire += p.specific.size();
        if (full) {
            for (auto plane : planes) {
                Editor e(a, nullptr, layer, plane, wire, r.nodes, r.refs, r.storage, r.work, stop);
                const auto reset = vector_clear_detail::reset_full_plane(e, plane);
                result.performed |= reset.performed;
                result.erased_lines += reset.erased_lines;
                unite(result.context_dirty, reset.context);
            }
        } else {
            const auto cleared = vector_clear_detail::clear_ordinary_vert_lines(
                a, layer, planes, scope, !(options.application_flags & 1), options.application_flags, wire, r.nodes,
                r.refs, r.storage, r.work, stop, nullptr, parents);
            result.performed = cleared.performed;
            result.erased_lines = cleared.erased_lines;
            result.immediate_dirty = cleared.changed;
            result.context_dirty = cleared.context;
        }
        layer.specific = encode_vector_line_archive(a);
        std::uint64_t output = layer.specific.size();
        for (const auto& p : layer.planes)
            charge(output, p.specific.size(), retas::capacity::section, "Clear encoded output wire limit");
        if (output > retas::capacity::section)
            throw std::length_error("Clear encoded output wire limit");
        result.storage_changed = !same_owner(layer, original);
        VectorBounds dirty = result.immediate_dirty;
        unite(dirty, result.context_dirty);
        result.document_damage = damage(dirty, c);
        vector_tool_output_detail::admit_output(layer, nullptr, r.storage, r.work, stop,
                                                vector_tool_output_detail::PaintProfile::LineSelection);
        poll(stop);
        d.layers[index] = std::move(layer);
        return result;
    }
    poll(stop);
    VectorClearMenuResult result;
    result.history_required = !select_target(d) && !generic_paint;
    const auto& original = d.layers.at(std::size_t(d.current_layer));
    const auto& c = original.common;
    auto layer = original;
    auto a = decode_vector_paint_archive(layer);
    if (a.border.common.resolution != numeric_detail::binary64(c.resolution * 16))
        throw std::invalid_argument("Clear Border DPI mismatch");
    graph_counts(a, layer, r.nodes, r.refs);
    vector_probe_detail::Budget budget{r.work, stop};
    vector_fill_detail::validate_paint_owners(a, layer, budget);
    if (generic_paint ||
        (select_target(d) && std::ranges::any_of(layer.planes, [](const Plane& p) { return vert(p.family); }))) {
        result = mixed_line_stage(a, layer, options, s, r, stop, false, d.base.dpi);
        store_vector_paint_archive(layer, a);
        result.storage_changed = !same_owner(layer, original);
        auto dirty = result.immediate_dirty;
        unite(dirty, result.context_dirty);
        result.document_damage = damage(dirty, c);
        vector_tool_output_detail::admit_output(layer, &a, r.storage, r.work, stop);
        poll(stop);
        d.layers[std::size_t(d.current_layer)] = std::move(layer);
        return result;
    }
    if (select_target(d) || generic_paint) {
        const bool full = s.state == SelectionLayerState::FullPlane;
        const auto scope = !full && int(s.state) >= 2 ? pure_scope(s, c, d.base.dpi, budget) : Scope{};
        if (!full && (options.application_flags & 0x11)) {
            const bool point = options.application_flags & 1;
            std::vector<std::size_t> planes;
            for (std::size_t i = 0; i < layer.planes.size(); ++i) {
                budget.charge();
                const auto& p = layer.planes[i];
                if (pure(p.family) && p.common.flags[1] && p.common.flags[2] && (point || p.common.flags[3]))
                    planes.push_back(i);
            }
            std::uint64_t wire = layer.specific.size();
            for (const auto& p : layer.planes)
                charge(wire, p.specific.size(), retas::capacity::section, "Select Clear input wire limit");
            const auto cleared =
                point ? vector_clear_detail::clear_pure_lines(a, layer, planes, scope, false, wire, r.nodes, r.refs,
                                                              r.storage, r.work, stop, options.application_flags & 4)
                      : vector_clear_detail::clear_pure_marked_trim_lines(a, layer, planes, wire, r.nodes, r.refs,
                                                                          r.storage, r.work, stop);
            result.performed = cleared.performed;
            result.erased_lines = cleared.erased_lines;
            result.immediate_dirty = cleared.changed;
            result.context_dirty = cleared.context;
        } else
            result = clear_select_lines(a, layer, options, full, r, stop);
        // Generic Pure children never enter the settled Vert history collector.
        // Damage truncates L/T/B toward zero; R is1-trunc(-R/16).
        const auto b = result.immediate_dirty;
        if (b.left < b.right && b.top < b.bottom) {
            const auto l = std::int64_t(b.left / 16) + c.x, t = std::int64_t(b.top / 16) + c.y,
                       z = std::int64_t(b.bottom / 16) + c.y, right = std::int64_t(b.right / 16) + 1 + c.x;
            result.document_damage = {integer(double(l)), integer(double(t)), integer(double(right - l)),
                                      integer(double(z - t))};
        }
        store_vector_paint_archive(layer, a);
        std::uint64_t output = layer.specific.size();
        for (const auto& p : layer.planes)
            charge(output, p.specific.size(), retas::capacity::section, "Select Clear encoded output wire limit");
        charge(output, 0, retas::capacity::section, "Select Clear encoded output wire limit");
        result.storage_changed = !same_owner(layer, original);
        vector_tool_output_detail::admit_output(layer, &a, r.storage, r.work, stop);
        poll(stop);
        d.layers[std::size_t(d.current_layer)] = std::move(layer);
        return result;
    }
    if (combined_route(options)) {
        std::vector<std::size_t> planes;
        for (std::size_t i = 0; i < layer.planes.size(); ++i) {
            budget.charge();
            const auto& p = layer.planes[i];
            if (p.common.flags[1] && p.common.flags[2] && p.common.flags[0] != 1)
                planes.push_back(i);
        }
        std::uint64_t wire = layer.specific.size();
        for (const auto& p : layer.planes)
            wire += p.specific.size();
        const auto cleared = vector_clear_detail::clear_combined_pure_faces(
            a, layer, planes, s.state, native ? &*native : nullptr, options.application_flags, wire, r.nodes, r.refs,
            r.storage, r.work, stop);
        result.performed = cleared.performed;
        result.erased_faces = cleared.erased_faces;
        result.erased_lines = cleared.erased_lines;
        result.immediate_dirty = cleared.changed;
        result.context_dirty = cleared.context;
        store_vector_paint_archive(layer, a);
        std::uint64_t output = layer.specific.size();
        for (const auto& p : layer.planes)
            charge(output, p.specific.size(), retas::capacity::section, "Clear encoded output wire limit");
        if (output > retas::capacity::section)
            throw std::length_error("Clear encoded output wire limit");
        result.storage_changed = !same_owner(layer, original);
        VectorBounds dirty = result.immediate_dirty;
        unite(dirty, result.context_dirty);
        result.document_damage = damage(dirty, c);
        vector_tool_output_detail::admit_output(layer, &a, r.storage, r.work, stop);
        poll(stop);
        d.layers[std::size_t(d.current_layer)] = std::move(layer);
        return result;
    }
    if (line_route(options) && s.state != SelectionLayerState::FullPlane &&
        std::ranges::any_of(layer.planes, [](const Plane& p) { return vert(p.family); })) {
        result = mixed_line_stage(a, layer, options, s, r, stop, true, d.base.dpi);
        store_vector_paint_archive(layer, a);
        result.storage_changed = !same_owner(layer, original);
        auto dirty = result.immediate_dirty;
        unite(dirty, result.context_dirty);
        result.document_damage = damage(dirty, c);
        vector_tool_output_detail::admit_output(layer, &a, r.storage, r.work, stop);
        poll(stop);
        d.layers[std::size_t(d.current_layer)] = std::move(layer);
        return result;
    }
    if (line_route(options)) {
        std::vector<std::size_t> planes;
        for (std::size_t i = 0; i < layer.planes.size(); ++i) {
            budget.charge();
            const auto& p = layer.planes[i];
            if (p.common.flags[1] && p.common.flags[2] && p.common.flags[0] != 1)
                planes.push_back(i);
        }
        const bool full = s.state == SelectionLayerState::FullPlane, marked = !(options.application_flags & 1);
        const auto scope = (full || marked) ? Scope{} : pure_scope(s, c, d.base.dpi, budget);
        std::uint64_t wire = layer.specific.size();
        for (const auto& p : layer.planes)
            wire += p.specific.size();
        const auto cleared = full ? vector_clear_detail::clear_pure_fullplane(a, layer, planes, wire, r.nodes, r.refs,
                                                                              r.storage, r.work, stop)
                             : marked && (options.application_flags & 0x10)
                                 ? vector_clear_detail::clear_pure_marked_trim_lines(a, layer, planes, wire, r.nodes,
                                                                                     r.refs, r.storage, r.work, stop)
                             : !marked && (options.application_flags & 4)
                                 ? vector_clear_detail::clear_contained_pure_lines(
                                       a, layer, planes, scope, wire, r.nodes, r.refs, r.storage, r.work, stop)
                                 : vector_clear_detail::clear_pure_lines(a, layer, planes, scope, marked, wire, r.nodes,
                                                                         r.refs, r.storage, r.work, stop);
        result.performed = cleared.performed;
        result.erased_lines = cleared.erased_lines;
        result.immediate_dirty = cleared.changed;
        result.context_dirty = cleared.context;
        store_vector_paint_archive(layer, a);
        std::uint64_t output = layer.specific.size();
        for (const auto& p : layer.planes)
            charge(output, p.specific.size(), retas::capacity::section, "Clear encoded output wire limit");
        if (output > retas::capacity::section)
            throw std::length_error("Clear encoded output wire limit");
        result.storage_changed = !same_owner(layer, original);
        VectorBounds dirty = result.immediate_dirty;
        unite(dirty, result.context_dirty);
        result.document_damage = damage(dirty, c);
        vector_tool_output_detail::admit_output(layer, &a, r.storage, r.work, stop);
        poll(stop);
        d.layers[std::size_t(d.current_layer)] = std::move(layer);
        return result;
    }
    // NULL616950 skips conversion/delete/materializer and keeps original wire/H.
    if (native && !native->available()) {
        vector_tool_output_detail::admit_output(layer, &a, r.storage, r.work, stop);
        poll(stop);
        return result;
    }
    std::uint64_t wire = layer.specific.size();
    for (const auto& p : layer.planes)
        wire += p.specific.size();
    Editor e(a.base, &a, layer, BorderOwnerTag{}, wire, r.nodes, r.refs, r.storage, r.work, stop);
    vector_boundary_detail::Integrator context(e);
    std::vector<std::size_t> planes;
    for (std::size_t i = 0; i < layer.planes.size(); ++i) {
        budget.charge();
        const auto& p = layer.planes[i];
        if (paint(p.family) && p.common.flags[1] && p.common.flags[2] && p.common.flags[0] != 1)
            planes.push_back(i);
    }
    if (s.state == SelectionLayerState::FullPlane) {
        for (auto plane : planes) {
            budget.charge();
            layer.planes[plane].common.flags[3] = 1;
            vector_material_detail::PaintLists list(layer.planes[plane]);
            for (int id : list.ids[0]) {
                budget.charge();
                e.value(a.faces, id).flags |= 0x10000;
            }
        }
    }
    std::vector<int> regions;
    if (native) {
        auto converted = vector_selection_detail::gradation_transfer(context, *native, {c.x, c.y});
        regions = std::move(converted.selected_regions);
        result.context_dirty = converted.converter_dirty;
    } else
        for (int id : a.border.regions) {
            budget.charge();
            const auto& region = e.value(a.regions, id);
            if (std::ranges::any_of(region.faces, [&](int face) {
                    budget.charge();
                    return bool(e.value(a.faces, face).flags & 0x10000);
                })) {
                regions.push_back(id);
                charge(r.storage, 4, retas::capacity::bytes, "Clear marked Region array storage limit");
            }
        }
    const auto deleted = vector_grouped_face_detail::delete_region_faces(context, regions, planes);
    result.erased_faces = deleted.erased_faces;
    result.immediate_dirty = deleted.immediate_dirty;
    unite(result.context_dirty, context.materialize_regions(regions, nullptr, true));
    context.publish();
    store_vector_paint_archive(layer, a);
    std::uint64_t output = layer.specific.size();
    for (const auto& p : layer.planes)
        charge(output, p.specific.size(), retas::capacity::section, "Clear encoded output wire limit");
    if (output > retas::capacity::section)
        throw std::length_error("Clear encoded output wire limit");
    result.storage_changed = !same_owner(layer, original);
    result.performed = deleted.storage_changed;
    VectorBounds dirty = result.immediate_dirty;
    unite(dirty, result.context_dirty);
    result.document_damage = damage(dirty, c);
    vector_tool_output_detail::admit_output(layer, &a, r.storage, r.work, stop);
    poll(stop);
    d.layers[std::size_t(d.current_layer)] = std::move(layer);
    return result;
}
VectorClearMenuResult fail(std::stop_token stop, const std::exception& ex, bool stale = false) {
    VectorClearMenuResult r;
    r.stale = stale;
    if (stop.stop_requested())
        r.cancelled = true;
    else {
        r.handled = false;
        r.error = ex.what();
    }
    return r;
}
VectorClearMenuResult direct(DocumentData& d, const VectorClearMenuOptions& o, const RegionSelection& s,
                             const FrozenVectorToolSelection* packet, std::stop_token stop,
                             std::map<int, int>* parents = nullptr) {
    try {
        poll(stop);
        if (!can_clear_vector_menu(d, o, s))
            throw std::invalid_argument("Clear requires a visible marked enabled supported vector owner");
        if (packet && (actual_line_target(d) || line_route(o)))
            throw std::invalid_argument("Line Clear does not consume Paint selection packets");
        if (coarse_miss(d, o, s))
            return {};
        const int index = d.current_layer, plane = d.layers.at(std::size_t(index)).current_plane;
        const auto dpi = std::bit_cast<std::uint64_t>(d.base.dpi);
        const std::array<int, 2> page{d.base.width(), d.base.height()};
        const auto witness = s;
        const auto mask_generation = witness.mask ? witness.mask->mutation_generation() : 0;
        Resources r;
        reserve(d, s, r.storage, r.work, stop);
        target_metadata(d, o, s);
        auto native = reserve_native(d, o, witness, packet, r, stop);
        auto frozen = witness;
        if (!scope_capture(d, o, witness))
            return admitted_apply(d, o, frozen, native, r, stop, false, parents);
        // The direct spatial producer has the same bounded source baseline as a
        // Session. Allocator reentry may change bytes/H without an epoch API here.
        reserve_witness_work(d, r, stop);
        const auto source = modal_detail::frozen(d, stop);
        if (witness.mask) {
            frozen.mask = std::make_shared<const BinaryMask>(*witness.mask);
            if (!packet)
                charge_mask_scan(*frozen.mask, r, stop);
        }
        const auto current = [&] {
            return (!witness.mask || witness.mask->mutation_generation() == mask_generation) &&
                   d.current_layer == index && index >= 0 && index < int(d.layers.size()) &&
                   d.layers[std::size_t(index)].current_plane == plane &&
                   std::bit_cast<std::uint64_t>(d.base.dpi) == dpi && d.base.width() == page[0] &&
                   d.base.height() == page[1] && s == witness && modal_detail::data_same(d, source) &&
                   packet_current(packet, s) && (packet || !frozen.mask || same_mask(*witness.mask, *frozen.mask));
        };
        if (!current())
            throw CaptureStale("Clear direct source changed during capture");
        native = prepare_native(d, o, frozen, std::move(native), r, stop);
        if (!current())
            throw CaptureStale("Clear direct source changed during selection preparation");
        auto prepared = d;
        if (!current())
            throw CaptureStale("Clear direct source changed during staging");
        const auto result = admitted_apply(prepared, o, frozen, native, r, stop, false, parents);
        if (!current())
            throw CaptureStale("Clear direct source changed before publication");
        poll(stop);
        d.layers[std::size_t(index)] = std::move(prepared.layers[std::size_t(index)]);
        return result;
    } catch (const std::exception& ex) {
        return fail(stop, ex, dynamic_cast<const CaptureStale*>(&ex));
    }
}
}  // namespace
VectorBounds vector_clear_detail::paint_clear_history_scope(const Layer& before, const Layer& after, VectorBounds scope,
                                                            std::uint64_t& storage, std::uint64_t& work,
                                                            std::stop_token stop) {
    for (const auto* owner : {&before, &after}) {
        charge(storage, 32ull * owner->specific.size() + 8192, retas::capacity::bytes,
               "Clear history footprint storage limit");
        vector_probe_detail::Budget{work, stop}.charge(16ull * owner->specific.size() + 1);
    }
    const auto old = decode_vector_paint_archive(before), now = decode_vector_paint_archive(after);
    const auto model_bounds = [](const auto& record) {
        const auto& b = record.value.scalars;
        return VectorBounds{b[0], b[1], b[2], b[3]};
    };
    // Native materializers may dissolve contours while returning zero damage.
    if (scope.left >= scope.right || scope.top >= scope.bottom)
        for (const auto* graph : {&old, &now}) {
            for (const auto& m : graph->base.models)
                unite(scope, model_bounds(m));
            for (const auto& l : graph->base.lines)
                unite(scope, l.value.archived_bounds);
            for (const auto& r : graph->regions)
                unite(scope, r.value.outer.archived_bounds);
            for (const auto& l : graph->loops)
                unite(scope, l.value.archived_bounds);
        }
    const auto include = [&](VectorBounds b) {
        // A zero/stale cache can move into the copy window after an edit. Include
        // both old and new endpoints so clear and copy select the same owner.
        const auto left = std::min(b.left, b.right), top = std::min(b.top, b.bottom);
        const auto right = std::int64_t(std::max(b.left, b.right)) + (b.left == b.right);
        const auto bottom = std::int64_t(std::max(b.top, b.bottom)) + (b.top == b.bottom);
        if (right > INT32_MAX || bottom > INT32_MAX)
            throw std::overflow_error("Clear history cache endpoint overflow");
        unite(scope, {left, top, int(right), int(bottom)});
    };
    const auto changes = [&](const auto& a, const auto& b, auto bounds) {
        std::map<int, VectorBounds> previous;
        for (const auto& record : a) {
            poll(stop);
            previous.emplace(record.index, bounds(record));
        }
        for (const auto& record : b) {
            poll(stop);
            const auto box = bounds(record);
            const auto it = previous.find(record.index);
            if (it == previous.end())
                include(box);
            else {
                if (it->second != box) {
                    include(it->second);
                    include(box);
                }
                previous.erase(it);
            }
        }
        for (const auto& [id, box] : previous) {
            (void)id;
            poll(stop);
            include(box);
        }
    };
    changes(old.base.models, now.base.models, model_bounds);
    changes(old.base.lines, now.base.lines, [](const auto& record) { return record.value.archived_bounds; });
    return scope;
}
void vector_clear_detail::admit_clear_driver_owner(const Layer& owner, std::uint64_t& work, std::stop_token stop) {
    std::uint64_t wire = owner.specific.size();
    charge(wire, 0, retas::capacity::section, "Clear driver vector wire size overflow");
    if (owner.planes.size() > retas::capacity::count)
        throw std::length_error("Clear driver child count count overflow");
    for (const auto& child : owner.planes)
        if ((child.family & 0xf0000000u) == 0x20000000u)
            charge(wire, child.specific.size(), retas::capacity::section, "Clear driver vector wire size overflow");
    if (owner.family == 0x21200000u || owner.family == 0x20800000u)
        vector_paint_input_detail::admit_graph_prefix(owner, work, stop);
    else if (vert_owner(owner.family))
        vert_graph_prefix(owner, work, stop);
    else
        throw std::invalid_argument("Clear driver unsupported vector owner envelope");
}
VectorClearMenuResult vector_clear_detail::clear_driver_owner(DocumentData& data, std::size_t index,
                                                              const VectorClearMenuOptions& options,
                                                              const RegionSelection& selection, bool prelude,
                                                              std::uint64_t& storage, std::uint64_t& work,
                                                              std::stop_token stop) {
    Resources costs{storage, work};
    struct Ledger {
        Resources& local;
        std::uint64_t& storage;
        std::uint64_t& work;
        ~Ledger() {
            storage = local.storage;
            work = local.work;
        }
    } ledger{costs, storage, work};
    poll(stop);
    const auto& source = data.layers.at(index);
    VectorClearMenuResult result;
    if (prelude && !(options.application_flags & 0x300)) {
        result.history_required = true;
        return result;
    }
    charge(costs.storage, source.planes.size() * sizeof(std::size_t), retas::capacity::bytes,
           "Clear companion view metadata limit");
    DocumentData view;
    view.base = data.base;
    view.current_layer = 0;
    view.layers = {source};
    auto& owner = view.layers[0];
    owner.planes.clear();
    owner.current_plane = -1;
    std::vector<std::size_t> slots;
    for (std::size_t p = 0; p < source.planes.size(); ++p) {
        poll(stop);
        const auto& child = source.planes[p];
        if ((child.family & 0xf0000000u) != 0x20000000u)
            continue;
        if (source.current_plane == int(p))
            owner.current_plane = int(owner.planes.size());
        slots.push_back(p);
        owner.planes.push_back(child);
    }
    if (owner.planes.empty()) {
        result.history_required = prelude;
        return result;
    }
    if (owner.current_plane < 0)
        owner.current_plane = 0;
    reserve(view, selection, costs.storage, costs.work, stop);
    target_metadata(view, options, selection, true);
    const bool generic_paint = source.family == 0x21200000u && !prelude;
    std::optional<FrozenVectorToolSelection> packet;
    std::optional<NativeSelection> native;
    if (!generic_paint) {
        if (prelude && spatial(options, selection) && !line_route(options) &&
            selection.state == SelectionLayerState::VectorIndicated) {
            if (!selection.vector_cache)
                throw std::invalid_argument("Clear state4 requires its actual208 cache");
            packet = freeze_cached_vector_tool_selection(*selection.vector_cache, selection.vector_cache_origin,
                                                         selection, stop);
        }
        native = reserve_native(view, options, selection, packet ? &*packet : nullptr, costs, stop);
        native = prepare_native(view, options, selection, std::move(native), costs, stop);
    }
    result = admitted_apply(view, options, selection, native, costs, stop, generic_paint);
    auto merged = source;
    merged.specific = std::move(owner.specific);
    merged.runtime_vector_high_water = owner.runtime_vector_high_water;
    merged.runtime_vector_face_colors = std::move(owner.runtime_vector_face_colors);
    for (std::size_t p = 0; p < slots.size(); ++p)
        merged.planes[slots[p]] = std::move(owner.planes[p]);
    poll(stop);
    data.layers[index] = std::move(merged);
    return result;
}
bool can_clear_vector_menu(const DocumentData& d, const VectorClearMenuOptions& o, const RegionSelection& s) noexcept {
    if (temp_pure_target(d)) {
        const auto& l = d.layers[std::size_t(d.current_layer)];
        const auto* p = d.active_plane();
        return o.runtime_enabled && int(s.state) >= 0 && int(s.state) <= 4 &&
               (!(o.application_flags & 1) || s.state != SelectionLayerState::Cleared) && !l.opaque &&
               l.common.flags[1] && l.common.flags[2] && !p->opaque && !p->raster && p->common.opacity_mode != 4 &&
               std::ranges::any_of(l.planes, [](const Plane& child) { return child.common.flags[1] != 0; });
    }
    if (vert_target(d)) {
        if (!o.runtime_enabled || int(s.state) < 0 || int(s.state) > 4 ||
            ((o.application_flags & 1) && s.state == SelectionLayerState::Cleared))
            return false;
        const auto& l = d.layers[std::size_t(d.current_layer)];
        const auto* p = d.active_plane();
        return !l.opaque && l.common.flags[1] && l.common.flags[2] && p && !p->opaque && !p->raster &&
               vert(p->family) && p->common.opacity_mode != 4 &&
               std::ranges::any_of(l.planes, [](const Plane& child) { return child.common.flags[1] != 0; });
    }
    if (select_target(d)) {
        if (!o.runtime_enabled || int(s.state) < 0 || int(s.state) > 4 ||
            ((o.application_flags & 1) && s.state == SelectionLayerState::Cleared))
            return false;
        const auto& l = d.layers[std::size_t(d.current_layer)];
        const auto* p = d.active_plane();
        return !l.opaque && l.common.flags[1] && l.common.flags[2] && p && !p->opaque && !p->raster &&
               (pure(p->family) || paint(p->family)) && p->common.opacity_mode != 4;
    }
    const bool lines = (o.application_flags & 0x100) != 0;
    if (!(o.application_flags & 0x300) || !o.runtime_enabled || int(s.state) < 0 || int(s.state) > 4 ||
        ((o.application_flags & 1) && s.state == SelectionLayerState::Cleared) || d.current_layer < 0 ||
        d.current_layer >= int(d.layers.size()))
        return false;
    const auto& l = d.layers[std::size_t(d.current_layer)];
    const auto* p = d.active_plane();
    if (l.opaque || l.family != 0x21200000 || !l.common.flags[1] || !l.common.flags[2] ||
        (!(o.application_flags & 1) && !l.common.flags[3]) || !p || p->opaque || p->raster ||
        (!paint(p->family) && !(lines && pure(p->family))) || p->common.opacity_mode == 4)
        return false;
    return std::ranges::any_of(l.planes, [](const Plane& child) { return child.common.flags[1] != 0; });
}
bool can_clear_vector_menu(const DocumentData& d, const VectorClearMenuOptions& o, const RegionSelection& s,
                           const FrozenVectorToolSelection& packet) noexcept {
    try {
        if (!can_clear_vector_menu(d, o, s) || actual_line_target(d) || line_route(o))
            return false;
        if (coarse_miss(d, o, s) || !spatial(o, s))
            return true;
        Resources r;
        return bool(reserve_native(d, o, s, &packet, r, {}));
    } catch (...) {
        return false;
    }
}
VectorClearMenuResult vector_clear_detail::clear_with_parents(DocumentData& d, const VectorClearMenuOptions& o,
                                                              const RegionSelection& selection,
                                                              std::map<int, int>& retained, std::stop_token stop) {
    std::map<int, int> parents;
    auto result = direct(d, o, selection, nullptr, stop, &parents);
    if (result.handled && result.error.empty() && !result.cancelled)
        retained = std::move(parents);
    return result;
}
VectorClearMenuResult apply_vector_clear_menu(DocumentData& d, const VectorClearMenuOptions& o,
                                              const RegionSelection& s, std::stop_token stop) {
    return direct(d, o, s, nullptr, stop);
}
VectorClearMenuResult apply_vector_clear_menu(DocumentData& d, const VectorClearMenuOptions& o,
                                              const RegionSelection& s, const FrozenVectorToolSelection& p,
                                              std::stop_token stop) {
    return direct(d, o, s, &p, stop);
}
struct VectorClearMenuSession::State {
    Document* document;
    std::optional<DocumentData> source;
    RegionSelection witness;
    std::uint64_t mask_generation;
    std::shared_ptr<const BinaryMask> mask;
    VectorClearMenuOptions options;
    int index, plane;
    double dpi;
    std::array<int, 2> page;
    std::uint64_t generation, selection_generation, preparation_storage{}, preparation_work{};
    bool miss{};
    std::optional<FrozenVectorToolSelection> packet;
    std::optional<NativeSelection> native;
    State(Document& d, VectorClearMenuOptions o, const FrozenVectorToolSelection* p, std::stop_token stop)
        : document(&d), witness(d.region_selection),
          mask_generation(witness.mask ? witness.mask->mutation_generation() : 0), options(o),
          index(d.data.current_layer),
          plane(d.data.active_plane() ? d.data.layers.at(std::size_t(index)).current_plane : -1), dpi(d.data.base.dpi),
          page{d.data.base.width(), d.data.base.height()}, generation(d.state_generation()),
          selection_generation(d.region_selection_generation()) {
        poll(stop);
        if (!settled(d) || !can_clear_vector_menu(d.data, o, witness))
            throw std::invalid_argument("Clear session requires a settled supported vector route");
        if (p && (actual_line_target(d.data) || line_route(o)))
            throw std::invalid_argument("Line Clear does not consume Paint selection packets");
        miss = coarse_miss(d.data, o, witness);
        if (miss)
            return;
        Resources r;
        reserve(d.data, witness, r.storage, r.work, stop);
        target_metadata(d.data, o, witness);
        const auto storage = r.storage, work = r.work;
        native = reserve_native(d.data, o, witness, p, r, stop);
        if (p && spatial(o, witness))
            packet = *p;
        reserve_witness_work(d.data, r, stop);
        source.emplace(modal_detail::frozen(d.data, stop));
        if (witness.mask)
            mask = std::make_shared<const BinaryMask>(*witness.mask);
        if (!current(false))
            throw CaptureStale("Clear source changed during capture");
        auto frozen = witness;
        if (mask)
            frozen.mask = mask;
        if (scope_capture(d.data, o, witness)) {
            native = prepare_native(d.data, o, frozen, std::move(native), r, stop);
            if (mask && !packet)
                charge_mask_scan(*mask, r, stop);
            if (!current())
                throw CaptureStale("Clear source changed during selection preparation");
        }
        preparation_storage = r.storage - storage;
        preparation_work = r.work - work;
    }
    bool current(bool compare_mask = true) const {
        const auto& d = *document;
        return (!witness.mask || witness.mask->mutation_generation() == mask_generation) && settled(d) &&
               d.state_generation() == generation && d.region_selection_generation() == selection_generation &&
               d.region_selection == witness && d.data.current_layer == index && index >= 0 &&
               index < int(d.data.layers.size()) && d.data.layers[std::size_t(index)].current_plane == plane &&
               std::bit_cast<std::uint64_t>(d.data.base.dpi) == std::bit_cast<std::uint64_t>(dpi) &&
               d.data.base.width() == page[0] && d.data.base.height() == page[1] &&
               can_clear_vector_menu(d.data, options, witness) &&
               (source ? modal_detail::data_same(d.data, *source) : coarse_miss(d.data, options, witness)) &&
               (!packet || packet_current(&*packet, d.region_selection)) &&
               (packet || !compare_mask || !mask || same_mask(*witness.mask, *mask));
    }
};
VectorClearMenuSession::VectorClearMenuSession(Document& d, VectorClearMenuOptions o)
    : VectorClearMenuSession(d, o, std::stop_token{}) {
}
VectorClearMenuSession::VectorClearMenuSession(Document& d, VectorClearMenuOptions o, std::stop_token stop)
    : state_(std::make_unique<State>(d, o, nullptr, stop)) {
}
VectorClearMenuSession::VectorClearMenuSession(Document& d, VectorClearMenuOptions o,
                                               const FrozenVectorToolSelection& p, std::stop_token stop)
    : state_(std::make_unique<State>(d, o, &p, stop)) {
}
VectorClearMenuSession::~VectorClearMenuSession() = default;
void VectorClearMenuSession::cancel() noexcept {
    state_.reset();
}
VectorClearMenuResult VectorClearMenuSession::finish(std::stop_token stop) {
    if (!state_) {
        VectorClearMenuResult r;
        r.handled = false;
        r.error = "Clear session is terminal";
        return r;
    }
    auto state = std::move(state_);
    bool publication_stale{};
    try {
        poll(stop);
        if (!state->current())
            throw CaptureStale("Clear captured source/selection changed");
        if (state->miss) {
            auto& doc = *state->document;
            BatchContentTarget target;
            doc.publish_vector_selection_content(doc.data, false, false, target, "清除矢量选区", state->generation,
                                                 stop, [&] { return state->current(); });
            return {};
        }
        auto& doc = *state->document;
        Resources r;
        reserve(doc.data, state->witness, r.storage, r.work, stop);
        charge(r.storage, state->preparation_storage, retas::capacity::bytes, "Clear retained selection storage limit");
        vector_probe_detail::Budget{r.work, stop}.charge(state->preparation_work);
        target_metadata(doc.data, state->options, state->witness);
        auto prepared = doc.data;
        auto frozen = state->witness;
        if (state->mask)
            frozen.mask = state->mask;
        const auto result = admitted_apply(prepared, state->options, frozen, state->native, r, stop);
        if (!state->current()) {
            publication_stale = true;
            throw CaptureStale("Clear source changed before publication");
        }
        poll(stop);
        BatchContentTarget target;
        target.layer = std::size_t(state->index);
        target.vector_content = true;
        const auto family = doc.data.layers[target.layer].family;
        target.vector_draw_history = family == 0x22100000u || family == 0x24400000u || family == 0x20000200u;
        // 66E730 -> 44D560 collects actual Vert children for every generic owner,
        // including all-Vert Temp and FullPlane. 646550 captures LC dependencies;
        // a whole-owner snapshot would incorrectly resurrect orphan geometry.
        if (result.history_required && target.vector_draw_history) {
            target.vector_draw_history = true;
            const auto& owner = doc.data.layers[target.layer];
            for (std::size_t i = 0; i < owner.planes.size(); ++i) {
                const auto& p = owner.planes[i];
                if (vert(p.family) && p.common.flags[1] && p.common.flags[2] &&
                    ((state->options.application_flags & 1) || p.common.flags[3]))
                    target.vector_draw_planes.push_back(i);
            }
        }
        auto dirty = result.context_dirty;
        unite(dirty, result.immediate_dirty);
        if (result.storage_changed && state->witness.state != SelectionLayerState::FullPlane && family == 0x21200000u)
            dirty = vector_clear_detail::paint_clear_history_scope(
                state->source->layers[target.layer], prepared.layers[target.layer], dirty, r.storage, r.work, stop);
        if (state->witness.state != SelectionLayerState::FullPlane) {
            // Keep a positive Scope for no-hit history. Include old/new LC bounds
            // so contained-copy history can restore a Line crossing that Scope.
            auto history_scope =
                target.vector_draw_history && result.history_required
                    ? pure_scope(frozen, doc.data.layers[target.layer].common, doc.data.base.dpi, {r.work, stop}).bounds
                    : dirty;
            if (target.vector_draw_history && result.history_required)
                unite(history_scope, dirty);
            target.vector_damage = std::array<std::int32_t, 4>{history_scope.left, history_scope.top,
                                                               history_scope.right, history_scope.bottom};
        }
        poll(stop);
        if (!state->current()) {
            publication_stale = true;
            throw CaptureStale("Clear source changed during history footprint preparation");
        }
        doc.publish_vector_selection_content(std::move(prepared), result.history_required, result.storage_changed,
                                             target, "清除矢量选区", state->generation, stop,
                                             [&] { return state->current(); });
        auto published = result;
        published.history_recorded = result.history_required;
        return published;
    } catch (const std::exception& ex) {
        return fail(stop, ex, publication_stale || dynamic_cast<const CaptureStale*>(&ex) || !state->current());
    }
}
VectorClearMenuResult execute_vector_clear_menu(Document& d, const VectorClearMenuOptions& o, std::stop_token stop) {
    try {
        VectorClearMenuSession session(d, o, stop);
        return session.finish(stop);
    } catch (const std::exception& ex) {
        return fail(stop, ex, dynamic_cast<const CaptureStale*>(&ex));
    }
}
VectorClearMenuResult execute_vector_clear_menu(Document& d, const VectorClearMenuOptions& o,
                                                const FrozenVectorToolSelection& p, std::stop_token stop) {
    try {
        VectorClearMenuSession session(d, o, p, stop);
        return session.finish(stop);
    } catch (const std::exception& ex) {
        return fail(stop, ex, dynamic_cast<const CaptureStale*>(&ex));
    }
}
}  // namespace retas
