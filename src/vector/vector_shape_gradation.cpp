#include "retas/capacity.hpp"
#include "vector_shape_gradation.hpp"
#include "vector_material_edit.hpp"
#include "vector_polyline_paint.hpp"
#include "../document/vector_document_geometry.hpp"
#include "../document/selection/selection_vector_render.hpp"
#include "retas/vector_extension_archive.hpp"
#include <bit>
#include <cmath>

namespace retas::vector_shape_gradation_detail {
namespace {
using namespace vector_material_detail;
constexpr std::uint64_t wire_limit = retas::capacity::section;
struct Budget {
    std::uint64_t wire{}, nodes{}, refs{}, storage{}, work{};
    void references(std::uint64_t n) { charge(refs, n, retas::capacity::counter, "Shape GRAD reference limit"); }
    void list(Reader& r, unsigned stride = 4) {
        const auto n = r.i32();
        r.require_count(n, stride, retas::capacity::count);
        references(n);
        r.take(std::size_t(n) * stride);
    }
    template <class F> void pool(Reader r, F inspect) {
        while (r.remaining()) {
            charge(nodes, 1, retas::capacity::counter, "Shape GRAD record limit");
            r.i32();
            auto leaf = r.section();
            inspect(leaf);
        }
    }
};
// Count variable prefixes before any typed codec or whole-owner allocation.
// Inactive material leaves remain opaque except their ownership list prefixes.
void prefix(const Layer& l, Budget& b) {
    Reader outer(l.specific);
    auto core = outer.section();
    core.section();
    core.section();
    core.section();
    auto base = core.section(), face = core.section(), shape = core.section();
    b.pool(base.section(), [&](Reader& r) {
        r.take(8);
        b.list(r);
    });
    b.pool(base.section(), [](Reader&) {});
    b.pool(base.section(), [&](Reader& r) {
        r.take(20);
        b.list(r);
    });
    b.pool(base.section(), [&](Reader& r) {
        b.list(r);
        r.take(56);
        for (int i = 0; i < 2; ++i)
            if (r.i32() >= 0)
                b.references(1);
    });
    b.pool(base.section(), [](Reader&) {});
    b.pool(base.section(), [&](Reader& r) { b.list(r, 8); });
    b.pool(face.section(), [&](Reader& r) { b.list(r, 8); });
    b.pool(face.section(), [&](Reader& r) {
        auto loop = r.section();
        b.list(loop, 8);
        b.list(r);
        b.list(r);
    });
    b.pool(face.section(), [](Reader&) {});
    b.pool(face.section(), [](Reader&) {});
    b.pool(face.section(), [&](Reader& r) {
        r.u32();
        b.list(r);
        b.list(r);
    });
    b.pool(face.section(), [&](Reader& r) {
        auto n = r.u32();
        r.take(n);
        n = r.u16();
        r.take(n);
        r.u32();
        b.list(r);
    });
    b.pool(shape.section(), [](Reader&) {});
    auto border = outer.section();
    border.section();
    auto specific = border.section(), topology = specific.section();
    b.list(topology);
    b.list(topology);
    b.list(specific);
    for (const auto& p : l.planes) {
        Reader r(p.specific);
        switch (p.family) {
        case 0x21110001:
        case 0x21120001:
            b.list(r);
            break;
        case 0x21210001:
        case 0x21220001: {
            auto topology = r.section(), lines = r.section();
            b.list(topology);
            b.list(topology);
            b.list(lines);
            break;
        }
        case 0x22100001:
        case 0x22100002:
            for (int i = 0; i < 3; ++i)
                b.list(r);
            break;
        case 0x40000002: {
            auto bundle = r.section(), t = bundle.section();
            b.list(t);
            b.list(t);
            b.list(bundle);
            auto line = r.section(), paint = r.section();
            b.list(line);
            for (int i = 0; i < 3; ++i)
                b.list(paint);
            b.list(r);
            break;
        }
        default:
            throw std::invalid_argument("Shape GRAD child family unsupported");
        }
    }
}
bool child_family(std::uint32_t family) {
    switch (family) {
    case 0x21110001:
    case 0x21120001:
    case 0x21210001:
    case 0x21220001:
    case 0x22100001:
    case 0x22100002:
    case 0x40000002:
        return true;
    default:
        return false;
    }
}
bool zero_position(const CommonElement& c) {
    for (const auto& p : c.position) {
        if (p.value == 0 && p.unit == -1 && p.reference == 0)
            continue;
        if (p.value != 0 || !std::isfinite(p.reference) || p.reference <= 0)
            return false;
        switch (p.unit) {
        case 0:
        case 1:
        case 2:
        case 3:
        case 5:
        case 6:
            break;
        default:
            return false;
        }
    }
    return true;
}
Budget metadata(const DocumentData& d) {
    const auto& l = d.layers.at(std::size_t(d.current_layer));
    const auto& c = l.common;
    Budget b;
    if (l.planes.size() > retas::capacity::count || (c.depth != 32 && c.depth != 64) || c.width <= 0 || c.height <= 0 ||
        c.width > retas::capacity::extent || c.height > retas::capacity::extent || !std::isfinite(d.base.dpi) ||
        d.base.dpi <= 0 || !std::isfinite(c.resolution) || c.resolution <= 0 || c.opacity != 100 || c.opacity_mode != 1)
        throw std::invalid_argument("Shape GRAD requires bounded finite-DPI normal32/64 owner");
    if (!zero_position(c))
        throw std::invalid_argument("Shape GRAD owner position unsupported");
    charge(b.wire, l.specific.size(), wire_limit, "Shape GRAD wire limit");
    for (const auto& p : l.planes) {
        if (p.opaque || p.raster || !child_family(p.family) ||
            p.common.resolution != numeric_detail::binary64(c.resolution * 16) || p.common.width || p.common.height ||
            p.common.depth || p.common.opacity != 100 || p.common.opacity_mode != 1)
            throw std::invalid_argument("Shape GRAD child profile unsupported");
        if (!zero_position(p.common))
            throw std::invalid_argument("Shape GRAD child position unsupported");
        charge(b.wire, p.specific.size(), wire_limit, "Shape GRAD wire limit");
    }
    vector_polyline_detail::reserve_document_snapshots(d, b.storage);
    charge(b.storage, 16 * b.wire + 4096 * 512, max_bytes, "Shape GRAD staging storage limit");
    charge(b.work, 8 * b.wire, max_work, "Shape GRAD parsing work limit");
    prefix(l, b);
    return b;
}
template <class T> T& value(std::vector<VectorPoolRecord<T>>& pool, int id) {
    auto i = std::ranges::find(pool, id, &VectorPoolRecord<T>::index);
    if (i == pool.end())
        throw std::invalid_argument("Shape GRAD dead reference");
    return i->value;
}
// The three Paint chains occupy one section inside the combined child. Keep
// every other framed byte, including all nested opaque tails, unchanged.
struct Combined {
    Bytes bundle, line, tail;
    Plane paint;
    explicit Combined(const Plane& p) {
        Reader r(p.specific);
        bundle = r.section().rest();
        line = r.section().rest();
        paint.specific = r.section().rest();
        tail = r.rest();
    }
    void publish(Plane& p) {
        Writer w;
        w.section(bundle);
        w.section(line);
        w.section(paint.specific);
        w.raw(tail);
        p.specific = std::move(w.data);
    }
};
void output(const Layer& l, Budget& b, std::stop_token stop) {
    poll(stop);
    const auto& c = l.common;
    const VectorRenderContext context{c.width, c.height, c.depth, c.resolution, 16, {}, std::nullopt, 2};
    const auto costs =
        vector_render_detail::shape_output_costs(decode_vector_shape_geometries(l), context, {b.storage, b.work}, stop);
    b.storage = costs.storage;
    b.work = costs.work;
    poll(stop);
}
void admit_backlink(const Bytes& raw, unsigned kind, int face, Budget& b, std::stop_token stop) {
    Reader r(raw);
    if (kind == 4) {
        const auto image = r.u32();
        r.take(image);
        const auto text = r.u16();
        r.take(text);
    }
    r.u32();
    if (kind == 2) {
        const auto n = r.i32();
        r.require_count(n, 4, retas::capacity::count);
        r.take(std::size_t(n) * 4);
    }
    const auto n = r.i32();
    r.require_count(n, 4, retas::capacity::count);
    charge(b.work, 32 * std::uint64_t(n), max_work, "Shape GRAD backlink work limit");
    unsigned matches{};
    for (int i = 0; i < n; ++i) {
        poll(stop);
        if (r.i32() == face && ++matches > 1)
            throw std::invalid_argument("Shape GRAD edited material has duplicate Face backlinks");
    }
}
Rect pixels(VectorBounds b) {
    if (b.left >= b.right || b.top >= b.bottom)
        return {};
    const auto l = std::int64_t(b.left) / 16, t = std::int64_t(b.top) / 16, r = 1 + std::int64_t(b.right) / 16,
               d = 1 + std::int64_t(b.bottom) / 16;
    if (r - l > INT32_MAX || d - t > INT32_MAX)
        throw std::overflow_error("Shape GRAD damage overflow");
    return {int(l), int(t), int(r - l), int(d - t)};
}
void unite(VectorBounds& a, VectorBounds b) {
    if (b.left >= b.right || b.top >= b.bottom)
        return;
    if (a.left >= a.right || a.top >= a.bottom)
        a = b;
    else
        a = {std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right),
             std::max(a.bottom, b.bottom)};
}
}  // namespace
bool target(const DocumentData& d) noexcept {
    const auto* p = d.active_plane();
    if (!p || d.current_layer < 0 || std::size_t(d.current_layer) >= d.layers.size())
        return false;
    const auto& l = d.layers[std::size_t(d.current_layer)];
    return !l.opaque && l.family == 0x40002000 && !p->opaque && !p->raster && p->family == 0x40000002 &&
           !l.common.flags[0] && l.common.flags[1] && !p->common.flags[0] && p->common.flags[1];
}
void admit_capture(const DocumentData& d) {
    if (!target(d))
        throw std::invalid_argument("Shape GRAD requires a visible nonbusy combined target");
    (void)metadata(d);
}
void mark_all(DocumentData& d) {
    if (!target(d))
        throw std::invalid_argument("Shape marks require a visible nonbusy combined target");
    auto b = metadata(d);
    const auto index = std::size_t(d.current_layer);
    vector_geometry_detail::validate(d.layers[index], b.storage, b.work, {});
    auto owner = d.layers[index];
    auto archive = decode_vector_shape_archive(owner);
    const auto plane = std::size_t(owner.current_plane);
    const auto ids = vector_extension_plane_references(owner.planes[plane]).extensions;
    charge(b.work, 32 * std::uint64_t(ids.size()) * (archive.shapes.size() + 1), max_work,
           "Shape mark traversal work limit");
    for (int id : ids)
        value(archive.shapes, id).flags |= 0x10000u;
    owner.planes[plane].common.flags[3] = !ids.empty();
    store_vector_shape_archive(owner, archive);
    d.layers[index] = std::move(owner);
}
GradationToolResult apply(DocumentData& d, const GradationToolSettings& s, GradationAxisPacket axis,
                          std::stop_token stop) {
    poll(stop);
    if (!target(d))
        throw std::invalid_argument("Shape GRAD requires a visible nonbusy combined target");
    auto b = metadata(d);
    if (s.stops.empty() || s.stops.size() > gradation_max_stops)
        throw std::invalid_argument("GRAD needs bounded nonempty finite ordered stops");
    std::optional<float> previous;
    for (const auto& n : s.stops) {
        if (!std::isfinite(n.position) || (previous && n.position < *previous))
            throw std::invalid_argument("GRAD stops must be finite and nondecreasing");
        previous = n.position;
    }
    auto checked = s;
    checked.add = 0;
    (void)gradation_tool_pixel(checked, axis, axis.start_x, axis.start_y, 64);
    GradationToolResult result;
    result.handled = result.accepted = true;
    if (!d.active_plane()->common.flags[3])
        return result;  // 5F44EB, before history construction.
    const auto& before = d.layers[std::size_t(d.current_layer)];
    vector_geometry_detail::validate(before, b.storage, b.work, stop);
    Layer owner = before;
    auto archive = decode_vector_shape_archive(owner);
    auto& a = archive.paint;
    const auto plane = std::size_t(owner.current_plane);
    Combined combined(owner.planes[plane]);
    PaintLists lists(combined.paint);
    const auto contains = [](const auto& ids, int id) { return std::ranges::find(ids, id) != ids.end(); };
    MaterialDetach detach{a, lists, owner, b.nodes, b.refs, b.storage, b.work, stop, {}, {}, false};
    // One allocation cursor per pool is retained through the whole occurrence
    // walk. Detach lazily initializes its own slots; reset them after creation
    // and then move its updated cursor back so holes/H do not get reconstructed.
    VectorSlots nodes(a.gradnodes, b.work, stop, owner.runtime_vector_high_water[9]),
        grads(a.gradations, b.work, stop, owner.runtime_vector_high_water[10]);
    VectorBounds dirty;
    const auto create = [&](auto& pool, VectorSlots& slots, unsigned slot, Bytes raw) {
        poll(stop);
        charge(b.nodes, 1, retas::capacity::counter, "Shape GRAD record limit");
        charge(b.wire, 8 + raw.size(), wire_limit, "Shape GRAD output wire limit");
        charge(b.storage, 512 + 4 * raw.size(), max_bytes, "Shape GRAD material storage limit");
        charge(b.work, 32 * (pool.size() + 1), max_work, "Shape GRAD material work limit");
        const int id = slots.allocate(b.work, stop);
        pool.push_back({id, std::move(raw), {}});
        std::ranges::sort(pool, {}, &VectorPoolRecord<Bytes>::index);
        a.face_high_water[slot - 6] = slots.high;
        owner.runtime_vector_high_water[slot] = slots.high;
        return id;
    };
    const auto shapes = vector_extension_plane_references(owner.planes[plane]).extensions;
    for (int id : shapes) {
        poll(stop);
        charge(b.work, 32 * (archive.shapes.size() + a.regions.size() + a.faces.size() + 1), max_work,
               "Shape GRAD traversal work limit");
        const auto& shape = value(archive.shapes, id);
        if (!(shape.flags & 0x10000) || shape.region < 0)
            continue;
        const auto& region = value(a.regions, shape.region);
        if (region.faces.empty() || region.faces.front() < 0)
            continue;
        const int face_id = region.faces.front();
        auto& face = value(a.faces, face_id);
        if (!contains(lists.ids[0], face_id))
            throw std::invalid_argument("Shape GRAD edited first Face requires current combined owner");
        const unsigned kind = face.flags & 15;
        if ((kind == 2 || kind == 4) && face.material >= 0 && !contains(lists.ids[kind == 2 ? 1 : 2], face.material))
            throw std::invalid_argument("Shape GRAD old material requires current combined owner");
        if ((kind == 2 || kind == 4) && face.material >= 0)
            admit_backlink(value(kind == 2 ? a.gradations : a.textures, face.material), kind, face_id, b, stop);
        VectorArchiveGradation g;
        g.flags = s.type | (s.dither_choice ? std::uint32_t(1u << (3 + s.dither_choice)) : 0u);
        g.start_x = axis.start_x;
        g.start_y = axis.start_y;
        g.end_x = axis.end_x;
        g.end_y = axis.end_y;
        g.minor_ratio_bits = std::bit_cast<std::uint32_t>(axis.minor_ratio);
        const int fresh = create(a.gradations, grads, 10, encode_vector_gradation(g));
        lists.ids[1].push_back(fresh);
        b.references(1);
        charge(b.wire, 4, wire_limit, "Shape GRAD output wire limit");
        for (const auto& node : s.stops) {
            g.stops.push_back(
                create(a.gradnodes, nodes, 9,
                       encode_vector_gradnode({node.color, std::bit_cast<std::uint32_t>(node.position), {}})));
            b.references(1);
            charge(b.wire, 4, wire_limit, "Shape GRAD output wire limit");
        }
        value(a.gradations, fresh) = encode_vector_gradation(g);
        // Prefix accounting above already includes every material reference.
        if ((kind == 2 || kind == 4) && face.material >= 0)
            detach.inspected.emplace(kind, face.material);
        detach.slots[0] = nodes;
        detach.slots[1] = grads;
        detach.detach(face_id, face);
        nodes = *detach.slots[0];
        grads = *detach.slots[1];
        face.flags = (face.flags & 0xfffffff2u) | 2u;
        face.material = fresh;
        g.faces.push_back(face_id);
        b.references(1);
        charge(b.wire, 4, wire_limit, "Shape GRAD output wire limit");
        value(a.gradations, fresh) = encode_vector_gradation(g);
        result.performed = true;
        unite(dirty, value(a.regions, face.region).outer.archived_bounds);
    }
    lists.publish(combined.paint);
    combined.publish(owner.planes[plane]);
    store_vector_shape_archive(owner, archive);
    std::uint64_t actual_wire{};
    charge(actual_wire, owner.specific.size(), wire_limit, "Shape GRAD output wire limit");
    for (const auto& child : owner.planes)
        charge(actual_wire, child.specific.size(), wire_limit, "Shape GRAD output wire limit");
    result.dirty = result.history_dirty = pixels(dirty);
    result.storage_changed = owner.specific != before.specific ||
                             owner.planes[plane].specific != before.planes[plane].specific ||
                             owner.runtime_vector_high_water != before.runtime_vector_high_water ||
                             !vector_runtime_detail::face_colors_equal(owner, before);
    // Admit the complete candidate through the real Shape consumer. No
    // Paint boundary materializer or spatial selection converter is invoked.
    output(owner, b, stop);
    poll(stop);
    d.layers[std::size_t(d.current_layer)] = std::move(owner);
    return result;
}
}  // namespace retas::vector_shape_gradation_detail
