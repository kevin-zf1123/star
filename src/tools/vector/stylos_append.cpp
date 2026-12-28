#include "stylos_append.hpp"
#include "retas/vector_geometry.hpp"
#include "retas/capacity.hpp"
#include <algorithm>

namespace retas::ink_detail {
namespace {
using Offsets = PoolOffsets;
void advance(int& id, std::int64_t base) {
    if (id < 0)
        return;
    if (id + base > INT32_MAX)
        throw std::length_error("DGA identity cannot be represented");
    id = int(id + base);
}
void shift(VectorLineArchive& a, const Offsets& base) {
    for (auto& r : a.vertices) {
        advance(r.index, base[0]);
        for (auto& i : r.value.subcurves)
            advance(i, base[2]);
    }
    for (auto& r : a.scales)
        advance(r.index, base[1]);
    for (auto& r : a.subcurves) {
        advance(r.index, base[2]);
        advance(r.value.vertex_a, base[0]);
        advance(r.value.vertex_b, base[0]);
        advance(r.value.model, base[3]);
        for (auto& i : r.value.scales)
            advance(i, base[1]);
    }
    for (auto& r : a.models) {
        advance(r.index, base[3]);
        advance(r.value.line, base[5]);
        for (auto& i : r.value.subcurves)
            advance(i, base[2]);
        for (auto& i : r.value.crosspoints)
            advance(i, base[4]);
    }
    for (auto& r : a.crosspoints)
        advance(r.index, base[4]);
    for (auto& r : a.lines) {
        advance(r.index, base[5]);
        for (auto& m : r.value.members)
            advance(m.model, base[3]);
    }
    for (unsigned i = 0; i < 6; ++i)
        advance(a.high_water[i], base[i]);
}
void copy_tail(Writer& w, Reader& r) {
    w.raw(r.take(r.remaining()));
}
void append_ids(Writer& w, Reader& original, Reader& more, std::int64_t base) {
    const auto a = original.i32(), b = more.i32();
    original.require_count(a, 4);
    more.require_count(b, 4);
    if (b > INT32_MAX - a)
        throw std::length_error("DGA plane reference count");
    w.i32(a + b);
    w.raw(original.take(std::size_t(a) * 4));
    for (int i = 0; i < b; ++i) {
        int id = more.i32();
        advance(id, base);
        w.i32(id);
    }
}
Bytes children(const Plane& target, const Plane& addition, const Offsets& base, bool whole_plane) {
    Reader a(target.specific), b(addition.specific);
    auto top = a.section(), t = b.section(), line = a.section(), l = b.section();
    Writer topology, lines, out;
    append_ids(topology, top, t, base[0]);
    append_ids(topology, top, t, base[3]);
    append_ids(lines, line, l, base[5]);
    // A sibling inherits the copied plane's extensions. Additional strokes
    // on an existing plane must preserve the receiving plane's own data.
    copy_tail(topology, whole_plane ? t : top);
    copy_tail(lines, whole_plane ? l : line);
    out.section(topology.data);
    out.section(lines.data);
    copy_tail(out, whole_plane ? b : a);
    return std::move(out.data);
}
}  // namespace
std::unique_ptr<Document> isolated_owner(const DocumentData& d) {
    auto& layer = d.layers.at(d.current_layer);
    auto& plane = layer.planes.at(layer.current_plane);
    DocumentData data;
    data.dga = true;
    data.base = d.base;
    auto& l = data.layers.emplace_back();
    l.family = layer.family;
    l.common = layer.common;
    l.current_plane = 0;
    auto& p = l.planes.emplace_back();
    p.family = plane.family;
    p.common = plane.common;
    Writer ids, lines, child;
    ids.i32(0);
    ids.i32(0);
    lines.i32(0);
    child.section(ids.data);
    child.section(lines.data);
    p.specific = std::move(child.data);
    VectorLineArchive empty;
    empty.high_water.fill(-1);
    l.specific = encode_vector_line_archive(empty);
    return std::make_unique<Document>(std::move(data));
}
namespace {
bool append_graph(Layer& target, const Layer& line, PoolOffsets* offsets, bool target_ink = false) {
    auto& p = target.planes.at(target.current_plane);
    const auto vert = [](auto f) { return f == 0x21210001 || f == 0x21220001; };
    if (line.planes.size() != 1 || line.family != target.family ||
        (line.planes.front().family != p.family && !(target_ink && vert(p.family) && vert(line.planes.front().family))))
        return false;
    auto graph = decode_vector_line_archive(line);
    if (target_ink) {
        for (auto& row : graph.lines)
            row.value.color = p.common.color;
        for (auto& row : graph.models)
            row.value.flags &= ~0x10000u;
    }
    if (!offsets && graph.lines.size() != 1)
        return false;
    if (offsets && std::ranges::any_of(graph.models, [](const auto& row) {
            return row.value.targets[0] >= 0 || row.value.targets[1] >= 0;
        }))
        return false;
    Reader old(target.specific);
    auto header = old.section(), pools = old.section();
    Writer head;
    Offsets base{};
    for (unsigned i = 0; i < 6; ++i) {
        auto last = header.i32();
        if (last < -1)
            return false;
        base[i] = std::int64_t(last) + 1;
        if (base[i] + graph.high_water[i] > INT32_MAX)
            return false;
        head.i32(int(base[i] + graph.high_water[i]));
    }
    copy_tail(head, header);
    shift(graph, base);
    // Both archives have been decoded and validated. The fresh graph is
    // disjoint in every typed pool, including its owner lists and width nodes.
    auto bytes = encode_vector_line_archive(graph);
    Reader source(bytes);
    (void)source.section();
    auto delta = source.section();
    auto ids = children(p, line.planes.front(), base, offsets && !target_ink);
    if (pools.remaining() + delta.remaining() < 24 ||
        pools.remaining() + delta.remaining() - 24 > retas::capacity::section)
        return false;
    Writer result;
    result.data.reserve(target.specific.size() + bytes.size());
    result.section(head.data);
    result.u32(std::uint32_t(pools.remaining() + delta.remaining() - 24));
    for (unsigned i = 0; i < 6; ++i) {
        auto a = pools.section(), b = delta.section();
        result.u32(std::uint32_t(a.remaining() + b.remaining()));
        copy_tail(result, a);
        copy_tail(result, b);
    }
    if (delta.remaining())
        return false;
    copy_tail(result, pools);
    copy_tail(result, old);
    if (result.data.size() > retas::capacity::section || ids.size() > retas::capacity::section)
        return false;
    for (unsigned i = 0; i < 6; ++i)
        target.runtime_vector_high_water[i] =
            std::max(target.runtime_vector_high_water[i].value_or(-1), std::max(int(base[i] - 1), graph.high_water[i]));
    target.specific = std::move(result.data);
    p.specific = std::move(ids);
    if (offsets)
        *offsets = base;
    return true;
}
}  // namespace
bool append_line(Layer& target, const Layer& line) {
    return append_graph(target, line, nullptr);
}
bool append_plane_graph(Layer& target, const Layer& source, PoolOffsets& offsets, bool target_ink) {
    return append_graph(target, source, &offsets, target_ink);
}
}  // namespace retas::ink_detail
