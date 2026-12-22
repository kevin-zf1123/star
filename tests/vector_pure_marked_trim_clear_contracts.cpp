#include "vector_raw_fixture.hpp"
#include "vector_load_expectations.hpp"
#include "vector_pure_marked_trim_fixture.hpp"
#include "vector_pure_marked_trim_legacy_fixture.hpp"
#include "../src/vector/edit/vector_pure_marked_trim_clear.hpp"
#include "retas/vector_color_metadata.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
#include <stop_token>

namespace allocation_hook {
long fail = -1, seen{};
std::stop_source* cancel{};
bool active{};
}  // namespace allocation_hook
void* operator new(std::size_t n) {
    if (allocation_hook::active) {
        const auto at = allocation_hook::seen++;
        if (at == allocation_hook::fail) {
            if (allocation_hook::cancel)
                allocation_hook::cancel->request_stop();
            else
                throw std::bad_alloc();
        }
    }
    if (void* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void* operator new[](std::size_t n) {
    return ::operator new(n);
}
void operator delete[](void* p) noexcept {
    ::operator delete(p);
}

namespace {
using namespace retas;
using namespace pure_marked_trim_fixture;
std::size_t checks{};
void check(bool yes, const char* what) {
    ++checks;
    if (!yes)
        throw std::runtime_error(what);
}
struct Ledger {
    std::uint64_t wire{}, nodes{}, refs{}, storage{}, work{};
};
Ledger ledger(const Layer& l, const VectorPaintArchive& a) {
    Ledger b;
    b.wire = l.specific.size();
    for (const auto& p : l.planes)
        b.wire += p.specific.size();
    b.nodes = a.base.vertices.size() + a.base.scales.size() + a.base.subcurves.size() + a.base.models.size() +
              a.base.crosspoints.size() + a.base.lines.size() + a.loops.size() + a.regions.size() + a.faces.size() +
              a.gradnodes.size() + a.gradations.size() + a.textures.size();
    b.refs = a.border.vertices.size() + a.border.models.size() + a.border.regions.size();
    for (const auto& v : a.base.vertices)
        b.refs += v.value.subcurves.size();
    for (const auto& sc : a.base.subcurves)
        b.refs += sc.value.scales.size();
    for (const auto& g : a.gradations) {
        const auto value = decode_vector_gradation(g.value);
        b.refs += value.stops.size() + value.faces.size();
    }
    for (const auto& t : a.textures)
        b.refs += decode_vector_texture(t.value).faces.size();
    for (const auto& m : a.base.models)
        b.refs += m.value.subcurves.size() + std::ranges::count_if(m.value.crosspoints, [](int id) { return id >= 0; });
    for (const auto& lc : a.base.lines)
        b.refs += lc.value.members.size();
    for (const auto& loop : a.loops)
        b.refs += loop.value.members.size();
    for (const auto& r : a.regions)
        b.refs += r.value.outer.members.size() + r.value.holes.size() + r.value.faces.size();
    for (const auto& child : l.planes) {
        if (child.family == 0x21110001 || child.family == 0x21120001)
            b.refs += vector_line_plane_references(child).size();
        else {
            vector_material_detail::PaintLists lists(child);
            for (const auto& ids : lists.ids)
                b.refs += ids.size();
        }
    }
    return b;
}
vector_clear_detail::ClearResult run(Layer& l, VectorPaintArchive& a, Ledger& b,
                                     const std::vector<std::size_t>& selected = {0, 1}, std::stop_token stop = {}) {
    return vector_clear_detail::clear_pure_marked_trim_lines(a, l, selected, b.wire, b.nodes, b.refs, b.storage, b.work,
                                                             stop);
}
void warm(Layer& l, Settings s) {
    if (s.warm) {
        l.runtime_vector_high_water[4] = 8;
        l.runtime_vector_high_water[5] = 8;
    }
}
void rgba(const DocumentData& d) {
    const auto want = pure_clear_research_v2::want_rgba();
    for (int depth : {32, 64}) {
        const auto image = d.composite(depth);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x)
                check(image.pixel(x, y) == want[std::size_t(y) * 16 + x], "complete independent RGBA");
    }
}
void literals() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (bool reverse : {false, true})
                for (bool heated : {false, true})
                    for (bool cp : {false, true})
                        for (unsigned marks = 0; marks < 16; ++marks) {
                            Settings s{marks, reverse, heated, cp, depth, alias};
                            auto d = decode_cel(fixture(s, false));
                            auto& l = d.layers[0];
                            warm(l, s);
                            auto a = decode_vector_paint_archive(l);
                            auto b = ledger(l, a);
                            auto expected = retas_test::raw_vector_fixture::live_document(fixture(s, true));
                            const auto out = run(l, a, b);
                            check(out.performed == (marks != 0) && out.erased_lines == (marks ? 1u : 0u),
                                  "ANY MC mark selects original LC");
                            check(out.changed == (marks ? VectorBounds{55, 87, 202, 106} : VectorBounds{}) &&
                                      out.context == out.changed,
                                  "saved dirty plus retained cache");
                            auto wanted_h = high_water(s, true);
                            wanted_h[8] = 0;
                            wanted_h[9] = wanted_h[10] = wanted_h[11] = -1;
                            std::array<int, 12> h{};
                            std::copy(a.base.high_water.begin(), a.base.high_water.end(), h.begin());
                            std::copy(a.face_high_water.begin(), a.face_high_water.end(), h.begin() + 6);
                            check(h == wanted_h, "all12 independent H");
                            std::array<std::optional<int>, 12> runtime{};
                            if (heated) {
                                runtime[4] = 8;
                                runtime[5] = 8;
                            }
                            if (marks)
                                runtime[5] = wanted_h[5];
                            if (marks && !cp && !endpoints(s).empty())
                                runtime[4] = wanted_h[4];
                            check(l.runtime_vector_high_water == runtime, "actual12 allocator runtime hints");
                            expected.layers[0].runtime_vector_high_water = runtime;
                            check(l.current_plane == 0 && vector_line_plane_references(l.planes[0]) == owner_order(s),
                                  "original ordinal and native fresh LC order");
                            l.specific = encode_vector_paint_archive(a);
                            const auto saved = encode_cel(d), wanted = encode_cel(expected);
                            if (saved != wanted) {
                                std::cerr << "case depth=" << depth << " reverse=" << reverse << " warm=" << heated
                                          << " cp=" << cp << " marks=" << marks << '\n';
                            }
                            check(saved == wanted, "complete independent CEL");
                            const auto reopened = decode_cel(saved);
                            check(encode_cel(reopened) == retas_test::load_expectation::file(saved),
                                  "stable complete save reopen");
                            rgba(d);
                            rgba(reopened);
                        }
}
void rejection() {
    for (int kind = 0; kind < 10; ++kind) {
        Settings s{5};
        auto d = decode_cel(fixture(s, false));
        auto& l = d.layers[0];
        auto a = decode_vector_paint_archive(l);
        auto b = ledger(l, a);
        std::vector<std::size_t> selected{0};
        std::stop_source stop;
        const auto before = encode_vector_paint_archive(a);
        if (kind == 0)
            stop.request_stop();
        if (kind == 1)
            b.storage = std::uint64_t(PTRDIFF_MAX);
        if (kind == 2)
            b.work = UINT64_MAX;
        if (kind == 3)
            b.nodes = UINT64_MAX;
        if (kind == 4)
            b.refs = UINT64_MAX;
        if (kind == 5)
            b.wire = std::uint64_t(UINT32_MAX);
        if (kind == 6)
            selected = {0, 999};
        if (kind == 7)
            selected = {0, 0};
        if (kind == 8)
            a.base.models[4].value.line = -1;
        if (kind == 9)
            a.base.vertices[4].value.subcurves.clear();
        const auto plane = l.planes[0].specific;
        const auto hints = l.runtime_vector_high_water;
        bool rejected{};
        try {
            (void)run(l, a, b, selected, stop.get_token());
        } catch (const std::exception&) {
            rejected = true;
        }
        check(rejected, "invalid/budget/stop rejects");
        if (kind == 8) {
            check(a.base.models[4].value.line == -1, "invalid backlink preserved");
            a.base.models[4].value.line = 0;
        }
        if (kind == 9) {
            check(a.base.vertices[4].value.subcurves.empty(), "invalid adjacency preserved");
            a.base.vertices[4].value.subcurves = {4};
        }
        check(encode_vector_paint_archive(a) == before && l.planes[0].specific == plane &&
                  l.runtime_vector_high_water == hints,
              "preflight before any mutation");
    }
}
void legacy_materials() {
    namespace old = pure_marked_trim_legacy_fixture;
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (auto kind : {old::Case::TrimNoMark, old::Case::TrimAll, old::Case::TrimPartialFirst}) {
                auto d = decode_cel(old::source(depth, alias, kind));
                auto& l = d.layers[0];
                auto a = decode_vector_paint_archive(l);
                auto b = ledger(l, a);
                const auto out = run(l, a, b, {0, 1, 2, 3});
                const auto wanted = old::result(kind);
                check(out.performed == wanted.performed && out.erased_lines == wanted.erased_lines &&
                          out.changed == wanted.immediate && out.context == wanted.broad_context,
                      "separate original staged native marked Trim literal result");
                check(l.runtime_vector_high_water == old::want_runtime_h(kind), "legacy complete H cursor literal");
                l.specific = encode_vector_paint_archive(a);
                const auto saved = encode_cel(d);
                check(saved == encode_cel(decode_cel(old::want(depth, alias, kind))),
                      "complete independent legacy CEL including hidden materials and suffixes");
                rgba(d);
                check(encode_cel(decode_cel(saved)) == retas_test::load_expectation::file(saved),
                      "legacy canonical reopen");
            }
}
void dissolution() {
    namespace old = pure_marked_trim_legacy_fixture;
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u}) {
            auto d = decode_cel(old::source(depth, alias, old::Case::TrimAll));
            auto& l = d.layers[0];
            auto a = decode_vector_paint_archive(l);
            for (int id : {4, 5})
                a.base.models[std::size_t(id)].value.flags &= ~0x40u;
            l.specific = encode_vector_paint_archive(a);
            auto expected = d;
            auto wanted = a;
            std::erase_if(wanted.base.vertices, [](const auto& row) { return row.index >= 4; });
            std::erase_if(wanted.base.models, [](const auto& row) { return row.index >= 4; });
            std::erase_if(wanted.base.subcurves, [](const auto& row) { return row.index >= 4; });
            wanted.base.lines.clear();
            wanted.base.high_water[5] = -1;
            wanted.border.vertices = {0, 1, 2, 3};
            wanted.border.models = {0, 1, 2, 3};
            std::erase_if(wanted.loops, [](const auto& row) { return row.index == 1; });
            wanted.regions[0].value.holes.clear();
            wanted.face_high_water[0] = 0;
            Writer links;
            links.i32(0);
            links.u8(0xc7);
            expected.layers[0].planes[0].specific = links.data;
            expected.layers[0].specific = encode_vector_paint_archive(wanted);
            auto b = ledger(l, a);
            const auto out = run(l, a, b, {0, 1, 2, 3});
            check(out.performed && out.erased_lines == 1 && out.changed == old::lc_saved &&
                      out.context == VectorBounds{32, 32, 225, 225},
                  "single aggregate materializer dissolves unoutlined rod");
            std::array<std::optional<int>, 12> hints{};
            hints[0] = 6;
            hints[2] = 5;
            hints[3] = 5;
            hints[5] = -1;
            hints[6] = 0;
            check(l.runtime_vector_high_water == hints, "actual complete geometry/LC/Loop retirement H");
            l.specific = encode_vector_paint_archive(a);
            const auto saved = encode_cel(d);
            check(saved == encode_cel(expected),
                  "independent complete dissolution CEL retains Face/material/scope fields");
            rgba(d);
            rgba(decode_cel(saved));
            check(encode_cel(decode_cel(saved)) == retas_test::load_expectation::file(saved),
                  "dissolution complete reopen");
        }
}
void variable_width() {
    for (int depth : {32, 64})
        for (bool reverse : {false, true})
            for (unsigned marks : {5u, 10u}) {
                Settings s{marks, reverse, false, false, depth};
                auto d = decode_cel(fixture(s, false));
                auto expected = retas_test::raw_vector_fixture::live_document(fixture(s, true));
                auto a = decode_vector_paint_archive(d.layers[0]);
                auto wanted = decode_vector_paint_archive(expected.layers[0]);
                const auto box = [](int id) { return VectorBounds{51 + 32 * (id - 4), 83, 110 + 32 * (id - 4), 110}; };
                const auto widths = [&](VectorPaintArchive& graph) {
                    for (int id = 4; id < 8; ++id) {
                        const int first = 2 * (id - 4);
                        graph.base.scales.push_back({first, {0x3f000000u, 0}, {}});
                        graph.base.scales.push_back({first + 1, {0x3fc00000u, 0x3f800000u}, {}});
                        graph.base.subcurves[std::size_t(id)].value.scales = {first, first + 1};
                        auto& m = graph.base.models[std::size_t(id)].value;
                        m.flags &= ~2u;
                        const auto bounds = box(id);
                        m.scalars[4] = bounds.left;
                        m.scalars[5] = bounds.top;
                        m.scalars[6] = bounds.right;
                        m.scalars[7] = bounds.bottom;
                    }
                    graph.base.high_water[1] = 7;
                };
                widths(a);
                widths(wanted);
                for (auto& line : wanted.base.lines) {
                    int low = 8, high = 3;
                    for (auto member : line.value.members) {
                        low = std::min(low, member.model);
                        high = std::max(high, member.model);
                    }
                    line.value.archived_bounds = {box(low).left, 83, box(high).right, 110};
                }
                const auto cuts = endpoints(s);
                for (std::size_t i = 0; i < cuts.size(); ++i) {
                    const auto [id, head] = cuts[i];
                    (void)id;
                    const unsigned radius = head ? 4u : 12u;
                    auto& cp = wanted.base.crosspoints[i].value;
                    cp.words[5] = head ? 96u + radius : 96u - radius;
                    cp.words[13] = head ? 96u - radius : 96u + radius;
                }
                d.layers[0].specific = encode_vector_paint_archive(a);
                expected.layers[0].specific = encode_vector_paint_archive(wanted);
                auto b = ledger(d.layers[0], a);
                const auto out = run(d.layers[0], a, b);
                const auto context = marks == 5 ? VectorBounds{55, 83, 206, 110} : VectorBounds{51, 83, 202, 110};
                check(out.performed && out.erased_lines == 1 && out.changed == VectorBounds{55, 87, 202, 106} &&
                          out.context == context,
                      "variable endpoint radius and saved damage");
                d.layers[0].specific = encode_vector_paint_archive(a);
                const auto saved = encode_cel(d);
                check(saved == encode_cel(expected), "independent variable-width CP/cache/node complete CEL");
                check(encode_cel(decode_cel(saved)) == retas_test::load_expectation::file(saved),
                      "variable-width complete reopen");
                rgba(d);
            }
}
void saved_bounds() {
    for (VectorBounds box : {VectorBounds{}, VectorBounds{202, 106, 55, 87}, VectorBounds{-4, -7, -2, -1}}) {
        Settings s{5};
        auto d = decode_cel(fixture(s, false));
        auto& l = d.layers[0];
        auto a = decode_vector_paint_archive(l);
        a.base.lines[0].value.archived_bounds = box;
        auto b = ledger(l, a);
        const auto out = run(l, a, b);
        const bool positive = box.left < box.right && box.top < box.bottom;
        const VectorBounds immediate = positive ? box : VectorBounds{},
                           context = positive ? VectorBounds{-4, -7, 202, 106} : VectorBounds{87, 87, 202, 106};
        check(out.performed && out.changed == immediate && out.context == context,
              "saved original LC damage and fresh retained cache are distinct");
        l.specific = encode_vector_paint_archive(a);
        check(encode_cel(d) == encode_cel(decode_cel(fixture(s, true))),
              "stale original cache does not rewrite retained geometry");
    }
}
void budget_edges() {
    for (int resource = 0; resource < 3; ++resource)
        for (bool over : {false, true}) {
            Settings s{5};
            auto d = decode_cel(fixture(s, false));
            auto& l = d.layers[0];
            auto a = decode_vector_paint_archive(l);
            auto b = ledger(l, a);
            const auto before = encode_vector_paint_archive(a);
            const auto plane = l.planes[0].specific;
            if (resource == 0)
                b.nodes = UINT64_MAX - 5 + (over ? 1 : 0);
            if (resource == 1)
                b.refs = UINT64_MAX - 7 + (over ? 1 : 0);
            if (resource == 2)
                b.wire = std::uint64_t(UINT32_MAX) - 480 + (over ? 1 : 0);
            bool rejected{};
            try {
                (void)run(l, a, b);
            } catch (const std::length_error&) {
                rejected = true;
            }
            check(rejected == over, "exact joint fresh LC/CP/member budget boundary");
            if (over)
                check(encode_vector_paint_archive(a) == before && l.planes[0].specific == plane,
                      "budget projection rejects before edit");
        }
}
void multiple_planes() {
    for (bool reverse : {false, true})
        for (bool heated : {false, true})
            for (int depth : {32, 64}) {
                Settings s{5, reverse, heated, false, depth};
                auto d = decode_cel(fixture(s, false));
                auto& l = d.layers[0];
                warm(l, s);
                auto a = decode_vector_paint_archive(l);
                auto second = a.base.lines[0];
                second.index = 1;
                second.suffix = {0xd7};
                a.base.lines[0].value.members = reverse ? std::vector<VectorLineMember>{{5, 0}, {4, 0}}
                                                        : std::vector<VectorLineMember>{{4, 1}, {5, 1}};
                a.base.lines[0].value.archived_bounds = {55, 87, 138, 106};
                second.value.members = reverse ? std::vector<VectorLineMember>{{7, 0}, {6, 0}}
                                               : std::vector<VectorLineMember>{{6, 1}, {7, 1}};
                second.value.archived_bounds = {119, 87, 202, 106};
                a.base.lines.push_back(second);
                a.base.high_water[5] = 1;
                for (int id : {6, 7})
                    a.base.models[std::size_t(id)].value.line = 1;
                auto child = l.planes[0];
                child.common.field_14 = 2;
                Writer links;
                links.i32(1);
                links.i32(1);
                links.u8(0xd8);
                child.specific = links.data;
                l.planes.insert(l.planes.begin() + 1, child);
                l.planes[2].common.field_14 = 3;
                l.current_plane = 2;
                l.specific = encode_vector_paint_archive(a);
                auto expected = d;
                auto wanted = a;
                wanted.base.lines.clear();
                for (int id : {4, 6})
                    wanted.base.models[std::size_t(id)].value.line = -1;
                wanted.base.models[5].value.line = 2;
                wanted.base.models[7].value.line = 0;
                for (int j = 0; j < 2; ++j) {
                    const int mc = reverse ? 4 + 2 * j : 5 + 2 * j;
                    const bool head = !reverse;
                    auto& m = wanted.base.models[std::size_t(mc)].value;
                    m.flags |= head ? 0x10u : 0x20u;
                    m.crosspoints[head ? 0 : 1] = j;
                    const auto raw_cp = cp_record(mc, head, true);
                    Reader reader(raw_cp);
                    VectorCrosspoint cp;
                    for (auto& word : cp.words)
                        word = reader.u32();
                    wanted.base.crosspoints.push_back({j, cp, {}});
                }
                VectorLine first, other;
                first.members = {{7, reverse ? 0 : 1}};
                first.color = 0xffffffff00000000ull;
                first.half_width_bits = 0x41000000;
                first.archived_bounds = model_box(7);
                other = first;
                other.members = {{5, reverse ? 0 : 1}};
                other.archived_bounds = model_box(5);
                wanted.base.lines = {{0, first, {}}, {2, other, {}}};
                wanted.base.high_water[4] = heated ? 8 : 1;
                wanted.base.high_water[5] = heated ? 8 : 2;
                for (int plane : {0, 1}) {
                    Writer w;
                    w.i32(1);
                    w.i32(plane ? 0 : 2);
                    w.u8(plane ? 0xd8 : 0xc7);
                    expected.layers[0].planes[std::size_t(plane)].specific = w.data;
                }
                expected.layers[0].specific = encode_vector_paint_archive(wanted);
                auto b = ledger(l, a);
                const auto output = run(l, a, b, {0, 1, 2});
                check(output.performed && output.erased_lines == 2 &&
                          output.changed == VectorBounds{55, 87, 202, 106} && output.context == output.changed,
                      "two Pure planes aggregate original Regions");
                check(l.current_plane == 2, "nonactive physical targets preserve active Paint ordinal");
                l.specific = encode_vector_paint_archive(a);
                const auto saved = encode_cel(d);
                check(saved == encode_cel(expected), "complete independent crossplane LC slot reuse CEL");
                check(l.runtime_vector_high_water[4] == (heated ? 8 : 1) &&
                          l.runtime_vector_high_water[5] == (heated ? 8 : 2),
                      "crossplane CP and LC allocator H");
                rgba(d);
                check(encode_cel(decode_cel(saved)) == retas_test::load_expectation::file(saved),
                      "crossplane save reopen");
            }
}
void no_targets() {
    Settings s{15};
    for (auto selected : {std::vector<std::size_t>{}, std::vector<std::size_t>{1}}) {
        auto d = decode_cel(fixture(s, false));
        auto& l = d.layers[0];
        auto a = decode_vector_paint_archive(l);
        const auto before = encode_cel(d);
        auto b = ledger(l, a);
        const auto out = run(l, a, b, selected);
        check(!out.performed && !out.erased_lines && out.context == VectorBounds{}, "no Pure target is a native no-op");
        l.specific = encode_vector_paint_archive(a);
        check(encode_cel(d) == before, "no target complete persistent content");
    }
}
void allocation() {
    Settings s{5, true, true, true};
    auto original = decode_cel(fixture(s, false));
    warm(original.layers[0], s);
    const auto original_bytes = encode_cel(original);
    long allocations{};
    {
        auto d = original;
        auto a = decode_vector_paint_archive(d.layers[0]);
        auto b = ledger(d.layers[0], a);
        allocation_hook::seen = 0;
        allocation_hook::fail = -1;
        allocation_hook::active = true;
        (void)run(d.layers[0], a, b);
        allocation_hook::active = false;
        allocations = allocation_hook::seen;
    }
    check(allocations > 0, "actual allocation sweep");
    for (bool cancellation : {false, true})
        for (long i = 0; i < allocations; ++i) {
            auto candidate = original;
            auto a = decode_vector_paint_archive(candidate.layers[0]);
            auto b = ledger(candidate.layers[0], a);
            std::stop_source stop;
            allocation_hook::seen = 0;
            allocation_hook::fail = i;
            allocation_hook::cancel = cancellation ? &stop : nullptr;
            allocation_hook::active = true;
            bool rejected{};
            try {
                (void)run(candidate.layers[0], a, b, {0, 1}, stop.get_token());
            } catch (const std::exception&) {
                rejected = true;
            }
            allocation_hook::active = false;
            allocation_hook::cancel = nullptr;
            check(rejected, "each actual allocation stop/badalloc discards candidate");
            check(encode_cel(original) == original_bytes, "real source remains complete and unchanged");
        }
}
}  // namespace
int main() {
    try {
        literals();
        legacy_materials();
        dissolution();
        variable_width();
        saved_bounds();
        budget_edges();
        multiple_planes();
        no_targets();
        rejection();
        allocation();
        std::cout << "PASS " << checks << " Pure marked Trim checks\n";
    } catch (const std::exception& e) {
        allocation_hook::active = false;
        std::cerr << "FAIL after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
