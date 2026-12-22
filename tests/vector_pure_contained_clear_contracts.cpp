#include "vector_load_expectations.hpp"
#include "vector_raw_fixture.hpp"
#include "vector_pure_contained_clear_fixture.hpp"
#include "../src/vector/edit/vector_pure_contained_clear.hpp"
#include "retas/vector_color_metadata.hpp"
#include <cstdlib>
#include <iostream>
#include <new>

namespace allocation_hook {
enum class Mode { Off, Count, Fail, Stop };
Mode mode{};
std::size_t calls{}, trigger{};
std::stop_source* stop{};
void hit() {
    if (mode == Mode::Off)
        return;
    ++calls;
    if (calls == trigger) {
        if (mode == Mode::Fail)
            throw std::bad_alloc{};
        if (mode == Mode::Stop)
            stop->request_stop();
    }
}
void begin(Mode m, std::size_t at = 0, std::stop_source* s = nullptr) {
    calls = 0;
    trigger = at;
    stop = s;
    mode = m;
}
void end() {
    mode = Mode::Off;
    stop = nullptr;
}
}  // namespace allocation_hook
void* operator new(std::size_t size) {
    allocation_hook::hit();
    if (void* p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc{};
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}

using namespace pure_contained_fixture;
namespace {
std::size_t checks{}, completed_literals{};
void check(bool ok, const char* why) {
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
struct Ledger {
    std::uint64_t wire{}, nodes{}, refs{}, storage{}, work{};
};
Ledger ledger(const Layer& l, const VectorPaintArchive& a) {
    Ledger out;
    out.wire = l.specific.size();
    for (const auto& p : l.planes)
        out.wire += p.specific.size();
    out.nodes = a.base.vertices.size() + a.base.scales.size() + a.base.subcurves.size() + a.base.models.size() +
                a.base.crosspoints.size() + a.base.lines.size() + a.loops.size() + a.regions.size() + a.faces.size() +
                a.gradnodes.size() + a.gradations.size() + a.textures.size();
    out.refs = a.border.vertices.size() + a.border.models.size() + a.border.regions.size();
    for (const auto& v : a.base.vertices)
        out.refs += v.value.subcurves.size();
    for (const auto& sc : a.base.subcurves)
        out.refs += sc.value.scales.size();
    for (const auto& m : a.base.models)
        out.refs +=
            m.value.subcurves.size() + std::ranges::count_if(m.value.crosspoints, [](int id) { return id >= 0; });
    for (const auto& lc : a.base.lines)
        out.refs += lc.value.members.size();
    for (const auto& loop : a.loops)
        out.refs += loop.value.members.size();
    for (const auto& r : a.regions)
        out.refs += r.value.outer.members.size() + r.value.holes.size() + r.value.faces.size();
    for (const auto& child : l.planes) {
        if (child.family == 0x21110001 || child.family == 0x21120001)
            out.refs += vector_line_plane_references(child).size();
        else {
            vector_material_detail::PaintLists lists(child);
            for (const auto& ids : lists.ids)
                out.refs += ids.size();
        }
    }
    for (const auto& r : a.gradations) {
        auto g = decode_vector_gradation(r.value);
        out.refs += g.stops.size() + g.faces.size();
    }
    for (const auto& r : a.textures)
        out.refs += decode_vector_texture(r.value).faces.size();
    return out;
}
vector_probe_detail::Scope scope(Case c, Ledger& b, std::shared_ptr<const BinaryMask>& mask) {
    auto s = selection(c);
    mask = s.mask;
    if (mask)
        return vector_probe_detail::Scope::masked(*mask, 16, {0, 0}, s.bounds, {b.work, {}});
    return vector_probe_detail::Scope::rectangle(
        {s.bounds.x * 16, s.bounds.y * 16, (s.bounds.x + s.bounds.width) * 16, (s.bounds.y + s.bounds.height) * 16});
}
vector_clear_detail::ClearResult run(Layer& l, VectorPaintArchive& a, const vector_probe_detail::Scope& s,
                                     const std::vector<std::size_t>& planes, Ledger& b, std::stop_token stop = {}) {
    return vector_clear_detail::clear_contained_pure_lines(a, l, planes, s, b.wire, b.nodes, b.refs, b.storage, b.work,
                                                           stop);
}
void full_bytes(const Bytes& got, const Bytes& want, const char* why) {
    check(got.size() == want.size(), why);
    for (std::size_t i = 0; i < got.size(); ++i)
        check(got[i] == want[i], why);
}
void pixels(const Raster& r, const std::vector<Pixel>& expected) {
    check(expected.size() == std::size_t(r.width) * std::size_t(r.height), "full RGBA dimensions");
    for (int y = 0; y < r.height; ++y)
        for (int x = 0; x < r.width; ++x)
            check(r.pixel(x, y) == expected[std::size_t(y) * std::size_t(r.width) + std::size_t(x)],
                  "full independently authored RGBA");
}
void rgba(const DocumentData& d) {
    for (int depth : {32, 64})
        pixels(d.composite(depth), want_rgba());
}
void verify(Case c, int depth, unsigned alias, Options o) {
    auto d = decode_cel(source(depth, alias, c, o));
    auto expected = retas_test::raw_vector_fixture::live_document(want(depth, alias, c, o));
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    auto budget = ledger(l, a);
    std::shared_ptr<const BinaryMask> mask;
    auto s = scope(c, budget, mask);
    if (o.warm)
        l.runtime_vector_high_water[5] = wire_h(c, false, o)[5];
    const auto original_hints = l.runtime_vector_high_water;
    if (!first_hit(c, o))
        expected = d;
    std::array<int, 12> source_h{};
    std::copy(a.base.high_water.begin(), a.base.high_water.end(), source_h.begin());
    std::copy(a.face_high_water.begin(), a.face_high_water.end(), source_h.begin() + 6);
    const auto original_current = l.current_plane;
    const auto result =
        run(l, a, s, o.multi ? std::vector<std::size_t>{0, 1, 2} : std::vector<std::size_t>{0, 1, 2, 3}, budget);
    const bool performed = first_hit(c, o);
    const unsigned erased = (hit(c) ? o.multi ? 2u : 1u : performed ? 1u : 0u);
    check(result.performed == performed && result.erased_lines == erased,
          "ALL admission/native performed and original LC count");
    const auto saved = o.multi ? (hit(c) ? lc_saved : VectorBounds{55, 87, 138, 106}) : o.saved;
    const auto dirty = saved.left < saved.right && saved.top < saved.bottom ? saved : VectorBounds{};
    check(result.changed == (performed ? dirty : VectorBounds{}), "immediate retains original saved LC bounds");
    check(result.context == (performed ? o.dissolve ? VectorBounds{32, 32, 225, 225} : dirty : VectorBounds{}),
          "one aggregate pending materializer context");
    check(l.current_plane == original_current, "nonactive multi-plane operation retains active child");
    std::array<int, 12> h{};
    std::copy(a.base.high_water.begin(), a.base.high_water.end(), h.begin());
    std::copy(a.face_high_water.begin(), a.face_high_water.end(), h.begin() + 6);
    check(h == (performed ? wire_h(c, true, o) : source_h),
          "all12 native saved pool H remain distinct from untouched warm runtime hints");
    const auto expected_archive = decode_vector_paint_archive(expected.layers[0]);
    full_bytes(encode_vector_paint_archive(a), encode_vector_paint_archive(expected_archive),
               "full positional archive including suffixes and hidden materials");
    if (performed) {
        check(l.runtime_vector_high_water[5] == wire_h(c, true, o)[5],
              "actual LC cursor retains cold/warm ordered release residue");
        if (o.dissolve)
            for (auto [slot, want] : std::array<std::pair<unsigned, int>, 4>{{{0, 6}, {2, 5}, {3, 5}, {6, 0}}})
                check(l.runtime_vector_high_water[slot] == want, "materializer shares aggregate runtime cursor");
    } else
        check(l.runtime_vector_high_water == original_hints, "ALL miss retains cold/warm runtime cursor");
    l.specific = encode_vector_paint_archive(a);
    const auto bytes = encode_cel(d);
    full_bytes(bytes, encode_cel(expected), "complete canonical CEL including child framing and previews");
    const auto reopened = decode_cel(bytes);
    full_bytes(encode_cel(reopened), retas_test::load_expectation::file(bytes), "stable full save/reopen");
    rgba(d);
    rgba(reopened);
    Reader previews(reopened.preview);
    for (const auto entry : std::array<std::array<int, 2>, 3>{{{1, 96}, {2, 48}, {4, 120}}}) {
        check(previews.u16() == entry[0], "independent preview tag");
        auto image = decode_offscreen(previews);
        check(image.width == entry[1] && image.height == entry[1] && image.depth == 32 && image.resolution == 144,
              "independent preview metadata");
        pixels(image, want_thumbnail_rgba(entry[1]));
    }
    check(previews.rest().empty(), "complete preview payload");
    ++completed_literals;
}
void literals() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (Case c : cases)
                for (bool reverse : {false, true})
                    for (bool marked : {false, true}) {
                        Options o;
                        o.reverse = reverse;
                        o.marked = marked;
                        verify(c, depth, alias, o);
                    }
    for (bool reverse : {false, true})
        for (bool warm : {false, true})
            for (bool sparse : {false, true})
                for (Case c : cases) {
                    Options o;
                    o.multi = true;
                    o.reverse = reverse;
                    o.warm = warm;
                    o.sparse = sparse;
                    verify(c, 64, 0x21120001, o);
                }
    for (Case c : {Case::ContainRectHit, Case::ContainMaskHit})
        for (bool reverse : {false, true}) {
            Options o;
            o.dissolve = true;
            o.reverse = reverse;
            verify(c, 32, 0x21110001, o);
        }
    for (VectorBounds saved : std::array<VectorBounds, 2>{{{200, 110, 300, 125}, {100, 100, 100, 100}}}) {
        Options o;
        o.saved = saved;
        // Strict native overlap admits a zero-area saved box lying inside the
        // scope as well as an incorrect positive overlapping cache.
        verify(Case::ContainRectHit, 32, 0x21110001, o);
    }
}
void retained_point() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (bool reverse : {false, true})
                for (bool carried : {false, true}) {
                    Options o;
                    o.reverse = reverse;
                    o.retained = true;
                    o.carried = carried;
                    auto d = decode_cel(source(depth, alias, Case::ContainRectHit, o));
                    auto expected =
                        retas_test::raw_vector_fixture::live_document(want(depth, alias, Case::ContainRectHit, o));
                    auto& l = d.layers[0];
                    auto a = decode_vector_paint_archive(l);
                    auto b = ledger(l, a);
                    BinaryMask mask(9, 8);
                    for (int y = 0; y < 8; ++y)
                        for (int x = 0; x < 9; ++x)
                            if (carried ? ((x != 2 && x != 4) || y != 2) : (x != 3 || y != 4))
                                mask.set(x, y);
                    auto s =
                        vector_probe_detail::Scope::masked(mask, carried ? 37 : 24, {0, 0}, std::nullopt, {b.work, {}});
                    vector_probe_detail::Graph probe(a.base, {b.work, {}});
                    check(probe.line_matches(a.base.lines[0].value, s, true, {b.work, {}}),
                          "coarse ALL passes while denser Point sees the hole");
                    const auto initial_nodes = b.nodes;
                    const auto out = run(l, a, s, {0}, b);
                    check(out.performed && out.erased_lines == 0 && out.changed == lc_saved && out.context == lc_saved,
                          "Point retains original LC and reports original admitted damage");
                    full_bytes(encode_vector_paint_archive(a),
                               encode_vector_paint_archive(decode_vector_paint_archive(expected.layers[0])),
                               "full independently authored Point retained split/CP/cache/H/suffix archive");
                    check(b.nodes == initial_nodes + (reverse && carried ? 11u : 5u),
                          "split consumes one new V/SC/MC and two CP live records");
                    for (auto [slot, want] : std::array<std::pair<unsigned, int>, 4>{{{0, reverse && carried ? 8 : 7},
                                                                                      {2, reverse && carried ? 8 : 7},
                                                                                      {3, reverse && carried ? 8 : 7},
                                                                                      {4, reverse && carried ? 3 : 1}}})
                        check(l.runtime_vector_high_water[slot] == want, "native split cursor H");
                    check(reverse && carried ? l.runtime_vector_high_water[5] == 1 : !l.runtime_vector_high_water[5],
                          "backward middle detach alone allocates fresh LC1");
                    l.specific = encode_vector_paint_archive(a);
                    const auto bytes = encode_cel(d);
                    full_bytes(bytes, encode_cel(expected), "full retained Point CEL");
                    auto reopened = decode_cel(bytes);
                    full_bytes(encode_cel(reopened), retas_test::load_expectation::file(bytes),
                               "retained Point save/reopen");
                    rgba(d);
                    rgba(reopened);
                    ++completed_literals;
                }
}
void noops() {
    for (auto targets : {std::vector<std::size_t>{}, std::vector<std::size_t>{1, 2, 3}, std::vector<std::size_t>{0}})
        for (auto s :
             {vector_probe_detail::Scope::rectangle({}), vector_probe_detail::Scope::rectangle({48, 80, 224, 128})}) {
            auto d = decode_cel(source(64, 0x21110001, Case::ContainRectMiss));
            auto& l = d.layers[0];
            auto a = decode_vector_paint_archive(l);
            auto budget = ledger(l, a);
            const auto original = encode_cel(d);
            const auto out = run(l, a, s, targets, budget);
            const bool performed = !targets.empty() && targets[0] == 0 && s.bounds != VectorBounds{};
            check(out.performed == performed, "empty selected/Paint-only/zero scope response");
            if (!performed) {
                l.specific = encode_vector_paint_archive(a);
                full_bytes(encode_cel(d), original, "no-op retains complete CEL");
            }
        }
    for (VectorBounds saved : std::array<VectorBounds, 4>{
             {{0, 0, 0, 0}, {300, 200, 100, 100}, {300, 200, 320, 220}, {224, 128, 224, 128}}}) {
        Options o;
        o.saved = saved;
        auto d = decode_cel(source(32, 0x21120001, Case::ContainRectHit, o));
        auto& l = d.layers[0];
        auto a = decode_vector_paint_archive(l);
        auto budget = ledger(l, a);
        const auto original = encode_cel(d);
        const auto out = run(l, a, vector_probe_detail::Scope::rectangle({48, 80, 224, 128}), {0}, budget);
        check(!out.performed && !out.erased_lines, "saved bbox four-edge miss");
        l.specific = encode_vector_paint_archive(a);
        full_bytes(encode_cel(d), original, "saved malformed bbox miss stays verbatim");
    }
}
// Raw typed snapshots deliberately accept malformed private inputs; the normal
// geometry encoder rejects those inputs before the leaf can be exercised.
Bytes snapshot(const VectorPaintArchive& a) {
    Writer w;
    const auto ints = [&](const auto& v) {
        w.i32(int(v.size()));
        for (auto n : v)
            w.i32(n);
    };
    const auto bounds = [&](VectorBounds b) {
        for (auto n : {b.left, b.top, b.right, b.bottom})
            w.i32(n);
    };
    const auto members = [&](const auto& v) {
        w.i32(int(v.size()));
        for (auto m : v) {
            w.i32(m.model);
            w.i32(m.selector);
        }
    };
    const auto pool = [&](const auto& rows, auto value) {
        w.i32(int(rows.size()));
        for (const auto& r : rows) {
            w.i32(r.index);
            value(r.value);
            w.section(r.suffix);
        }
    };
    ints(a.base.high_water);
    ints(a.face_high_water);
    pool(a.base.vertices, [&](const auto& v) {
        w.i32(v.x);
        w.i32(v.y);
        ints(v.subcurves);
    });
    pool(a.base.scales, [&](const auto& v) {
        w.u32(v.scale_bits);
        w.u32(v.parameter_bits);
    });
    pool(a.base.subcurves, [&](const auto& v) {
        for (auto n : {v.vertex_a, v.vertex_b, v.control_x, v.control_y, v.model})
            w.i32(n);
        ints(v.scales);
    });
    pool(a.base.models, [&](const auto& v) {
        ints(v.subcurves);
        w.u32(v.flags);
        w.i32(v.line);
        ints(v.target_kinds);
        ints(v.targets);
        ints(v.scalars);
        ints(v.crosspoints);
    });
    pool(a.base.crosspoints, [&](const auto& v) {
        for (auto n : v.words)
            w.u32(n);
    });
    pool(a.base.lines, [&](const auto& v) {
        members(v.members);
        w.u32(v.half_width_bits);
        w.u64(v.color);
        bounds(v.archived_bounds);
    });
    const auto loop = [&](const auto& v) {
        members(v.members);
        w.i32(v.region);
        bounds(v.archived_bounds);
        w.section(v.suffix);
    };
    pool(a.loops, loop);
    pool(a.regions, [&](const auto& v) {
        loop(v.outer);
        ints(v.holes);
        ints(v.faces);
    });
    pool(a.faces, [&](const auto& v) {
        w.i32(v.region);
        w.u32(v.flags);
        w.u64(v.color);
        w.i32(v.material);
    });
    const auto bytes = [&](const auto& v) { w.section(v); };
    pool(a.gradnodes, bytes);
    pool(a.gradations, bytes);
    pool(a.textures, bytes);
    ints(a.border.vertices);
    ints(a.border.models);
    ints(a.border.regions);
    for (const auto* raw : {&a.base.header_suffix, &a.base.body_suffix, &a.base.layer_suffix, &a.border.topology_suffix,
                            &a.border.specific_suffix, &a.border.record_suffix, &a.face_header_suffix,
                            &a.face_body_suffix, &a.core_suffix, &a.outer_suffix})
        w.section(*raw);
    return w.data;
}
void rejection() {
    for (int kind = 0; kind < 19; ++kind) {
        auto d = decode_cel(source(64, 0x21120001, Case::ContainRectHit));
        auto& l = d.layers[0];
        auto a = decode_vector_paint_archive(l);
        auto b = ledger(l, a);
        auto selected = std::vector<std::size_t>{0};
        std::stop_source stop;
        if (kind == 0)
            stop.request_stop();
        if (kind == 1)
            b.work = capacity::counter;
        if (kind == 2)
            b.storage = capacity::bytes;
        if (kind == 3)
            b.wire = capacity::section + 1;
        if (kind == 4)
            b.nodes = capacity::counter;
        if (kind == 5)
            b.refs = capacity::counter;
        if (kind == 6)
            selected = {0, 999};
        if (kind == 7)
            selected = {0, 0};
        if (kind == 8)
            l.planes[0].opaque = true;
        if (kind == 9)
            l.planes[0].common.resolution = 1;
        if (kind == 10)
            a.base.lines[0].value.members.push_back({4, 1});
        if (kind == 11)
            vector_graph_detail::record(a.base.models, 5).value.line = -1;
        if (kind == 12)
            vector_graph_detail::record(a.base.models, 5).value.subcurves.clear();
        if (kind == 13)
            vector_graph_detail::record(a.base.subcurves, 5).value.model = 4;
        if (kind == 14)
            vector_graph_detail::record(a.base.vertices, 6).value.subcurves.clear();
        if (kind == 15)
            vector_graph_detail::record(a.base.models, 5).value.targets[0] = 999;
        if (kind == 16)
            a.loops[1].value.members.pop_back();
        if (kind == 18)
            b.nodes = 1;
        if (kind == 17) {
            Plane duplicate = l.planes[0];
            duplicate.common.field_14 = 5;
            l.planes.push_back(duplicate);
            selected = {0, 4};
        }
        const auto bytes = snapshot(a);
        std::vector<Bytes> planes;
        for (const auto& child : l.planes)
            planes.push_back(child.specific);
        const auto hints = l.runtime_vector_high_water;
        bool rejected{};
        try {
            (void)run(l, a, vector_probe_detail::Scope::rectangle({48, 80, 224, 128}), selected, b, stop.get_token());
        } catch (const std::exception&) {
            rejected = true;
        }
        check(rejected, "resource/stop/late child/illegal ownership rejects before edits");
        full_bytes(snapshot(a), bytes, "preflight rejection preserves full candidate archive");
        check(l.planes.size() == planes.size() && l.runtime_vector_high_water == hints,
              "preflight preserves all planes and cursor hints");
        for (std::size_t i = 0; i < planes.size(); ++i)
            full_bytes(l.planes[i].specific, planes[i], "preflight preserves complete child payload");
    }
}
void late_resources() {
    const auto source_data = decode_cel(source(32, 0x21110001, Case::ContainRectHit));
    BinaryMask mask(9, 8);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 9; ++x)
            if ((x != 2 && x != 4) || y != 2)
                mask.set(x, y);
    auto probe_layer = source_data.layers[0];
    auto probe_graph = decode_vector_paint_archive(probe_layer);
    auto used = ledger(probe_layer, probe_graph);
    auto s = vector_probe_detail::Scope::masked(mask, 37, {0, 0}, std::nullopt, {used.work, {}});
    check(run(probe_layer, probe_graph, s, {0}, used).performed, "bounded retained resource reference");
    bool partial{};
    for (int kind = 0; kind < 5; ++kind) {
        auto candidate = source_data;
        auto& l = candidate.layers[0];
        auto a = decode_vector_paint_archive(l);
        auto b = ledger(l, a);
        if (kind == 0)
            b.nodes = capacity::counter;
        if (kind == 1)
            b.refs = capacity::counter;
        if (kind == 2)
            b.wire = capacity::section - 100;
        if (kind == 3)
            b.storage = capacity::bytes - used.storage + 1;
        if (kind == 4)
            b.work = capacity::counter - used.work + 9;
        bool rejected{};
        try {
            (void)run(l, a, s, {0}, b);
        } catch (const std::length_error&) {
            rejected = true;
        }
        check(rejected, "joint node/reference/wire/storage/work ledger rejects new Point work");
        partial |= a.base.vertices.size() > 7;
        full_bytes(encode_cel(source_data, SavePolicy::ExactRaw, true), source(32, 0x21110001, Case::ContainRectHit),
                   "late private candidate failures leave original complete input unchanged");
    }
    check(partial, "resource tests reach a partially allocated private split before discard");
}
void allocations(bool retained = false) {
    const auto source_data = decode_cel(source(32, 0x21110001, Case::ContainRectHit));
    auto layer = source_data.layers[0];
    auto archive = decode_vector_paint_archive(layer);
    auto b = ledger(layer, archive);
    BinaryMask mask(9, 8);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 9; ++x)
            if ((x != 2 && x != 4) || y != 2)
                mask.set(x, y);
    const auto s = retained ? vector_probe_detail::Scope::masked(mask, 37, {0, 0}, std::nullopt, {b.work, {}})
                            : vector_probe_detail::Scope::rectangle({48, 80, 224, 128});
    allocation_hook::begin(allocation_hook::Mode::Count);
    const auto successful = run(layer, archive, s, {0}, b);
    const auto count = allocation_hook::calls;
    allocation_hook::end();
    check(successful.performed && count > 0, "count actual leaf allocations");
    Document live(source_data);
    live.transact("real old Redo", [](auto& d) { d.layers[0].common.name = ascii("redo survives"); });
    live.undo();
    check(live.can_redo(), "seed real old Redo");
    const auto live_bytes = encode_cel(live.data);
    const auto generation = live.state_generation();
    for (auto mode : {allocation_hook::Mode::Fail, allocation_hook::Mode::Stop})
        for (std::size_t at = 1; at <= count; ++at) {
            auto candidate = live.data;
            auto& target = candidate.layers[0];
            auto graph = decode_vector_paint_archive(target);
            auto counts = ledger(target, graph);
            std::stop_source stop;
            bool rejected{};
            allocation_hook::begin(mode, at, &stop);
            try {
                (void)run(target, graph, s, {0}, counts, stop.get_token());
            } catch (const std::exception&) {
                rejected = true;
            }
            allocation_hook::end();
            check(rejected, "every actual allocation failure/stop discards candidate");
            check(mode != allocation_hook::Mode::Stop || stop.stop_requested(), "allocation-triggered stop delivered");
            check(live.state_generation() == generation && !live.can_undo() && live.can_redo(),
                  "private leaf failure leaves actual history and generation");
            full_bytes(encode_cel(live.data), live_bytes,
                       "private candidate never publishes on allocation stop/failure");
        }
    live.redo();
    check(live.data.layers[0].common.name == ascii("redo survives"),
          "real old Redo executable after complete allocation sweep");
    std::cout << (retained ? "retained allocation points=" : "whole allocation points=") << count << "; ";
}
}  // namespace
int main() {
    try {
        literals();
        retained_point();
        noops();
        rejection();
        late_resources();
        allocations();
        allocations(true);
        std::cout << "PASS " << checks << " checks; " << completed_literals << " complete independent CEL cases\n";
        return 0;
    } catch (const std::exception& e) {
        allocation_hook::end();
        std::cerr << "FAIL after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
