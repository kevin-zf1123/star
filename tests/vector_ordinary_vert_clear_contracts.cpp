#include "vector_load_expectations.hpp"
#include "../src/vector/edit/vector_ordinary_vert_clear.hpp"
#include "vector_ordinary_vert_clear_fixture.hpp"
#include <iostream>

namespace {
using namespace retas;
using namespace ordinary_vert_clear_oracle;
std::size_t checks{};
void check(bool value, const char* text) {
    ++checks;
    if (!value)
        throw std::runtime_error(text);
}
struct Ledger {
    std::uint64_t wire{}, nodes{}, refs{}, storage{}, work{};
};
Ledger ledger(const Layer& layer, const VectorLineArchive& a) {
    Ledger b;
    b.wire = layer.specific.size();
    for (const auto& p : layer.planes)
        b.wire += p.specific.size();
    b.nodes = a.vertices.size() + a.scales.size() + a.subcurves.size() + a.models.size() + a.crosspoints.size() +
              a.lines.size();
    for (const auto& v : a.vertices)
        b.refs += v.value.subcurves.size();
    for (const auto& s : a.subcurves)
        b.refs += s.value.scales.size();
    for (const auto& m : a.models)
        b.refs += m.value.subcurves.size() + std::ranges::count_if(m.value.crosspoints, [](int id) { return id >= 0; });
    for (const auto& l : a.lines)
        b.refs += l.value.members.size();
    for (const auto& p : layer.planes) {
        const auto t = vector_line_plane_topology(p);
        b.refs += t.vertices.size() + t.models.size() + t.lines.size();
    }
    return b;
}
vector_clear_detail::ClearResult run(Layer& l, VectorLineArchive& a, const vector_probe_detail::Scope& scope,
                                     bool marks, unsigned flags, const std::vector<std::size_t>& planes, Ledger& b,
                                     std::stop_token stop = {}) {
    return vector_clear_detail::clear_ordinary_vert_lines(a, l, planes, scope, marks, flags, b.wire, b.nodes, b.refs,
                                                          b.storage, b.work, stop);
}
void complete(const DocumentData& got, const DocumentData& want) {
    check(encode_cel(got) == encode_cel(want), "complete CEL matches independently authored positional wanted");
    const auto& l = got.layers[0];
    const auto graph = decode_vector_line_archive(l);
    for (unsigned i = 0; i < 6; ++i)
        check(l.runtime_vector_high_water[i] == graph.high_water[i], "touched runtime H equals exact wanted wire H");
    for (unsigned i = 6; i < 12; ++i)
        check(!l.runtime_vector_high_water[i], "unused runtime pool hints remain unset");
    check(!got.has_unrendered_content(), "persistent normal Document consumer admits edited graph");
    const auto saved = encode_cel(got);
    const auto reopened = decode_cel(saved);
    check(encode_cel(reopened) == retas_test::load_expectation::file(saved), "complete edited CEL reopens exactly");
    for (const auto* data : {&got, &reopened})
        for (int depth : {32, 64}) {
            const auto raster = data->composite(depth);
            check(raster.width == 64 && raster.height == 32 && raster.depth == depth,
                  "normal composite dimensions/depth");
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 64; ++x)
                    check(raster.pixel(x, y) == Pixel{}, "entire independent transparent RGBA consumer oracle");
        }
}
void whole_cases() {
    for (int depth : {32, 64})
        for (unsigned family : {0x22100000u, 0x24400000u, 0x20000200u})
            for (unsigned alias : {0x21210001u, 0x21220001u})
                for (int selector : {0, 1})
                    for (bool hidden : {false, true})
                        for (unsigned flags : {0x100u, 0x200u, 0x300u, 0x304u}) {
                            auto d = whole(depth, family, alias, selector, false, hidden);
                            const auto want = whole(depth, family, alias, selector, true, hidden);
                            auto& l = d.layers[0];
                            auto a = decode_vector_line_archive(l);
                            auto b = ledger(l, a);
                            const auto original_refs = b.refs, original_nodes = b.nodes;
                            const auto out = run(l, a, {}, true, flags, {0}, b);
                            check(out.performed && out.erased_lines == 1,
                                  "ANY MC mark admits Whole LC regardless of high flags/contain");
                            check(out.changed == marked_cleared0.immediate && out.context == marked_cleared0.context,
                                  "Whole uses exact original saved dirty");
                            check(b.nodes == a.vertices.size() + a.scales.size() + a.subcurves.size() +
                                                 a.models.size() + a.crosspoints.size() + a.lines.size(),
                                  "live node ledger follows deep release");
                            check(b.nodes < original_nodes && b.refs >= original_refs,
                                  "only live nodes refund; cumulative refs do not refund");
                            l.specific = encode_vector_line_archive(a);
                            complete(d, want);
                        }
}
vector_probe_detail::Scope scope(bool mask, Ledger& b, const BinaryMask& bits) {
    return mask ? vector_probe_detail::Scope::masked(bits, 16, {0, 0}, Rect{8, 7, 8, 2}, {b.work, {}})
                : vector_probe_detail::Scope::rectangle({128, 112, 256, 144});
}
void point_cases() {
    auto selection = actual_mask(SelectionLayerState::Mask);
    const auto& mask = *selection.mask;
    for (int depth : {32, 64})
        for (unsigned family : {0x22100000u, 0x24400000u, 0x20000200u})
            for (unsigned alias : {0x21210001u, 0x21220001u})
                for (bool masked : {false, true})
                    for (bool reverse : {false, true})
                        for (unsigned flags : {0x101u, 0x201u, 0x301u, 0x111u}) {
                            auto d = reverse ? ordinary_vert_clear_reverse_oracle::literal(depth, family, alias, false,
                                                                                           masked)
                                             : point_partial(depth, family, alias, false, masked);
                            const auto want = reverse ? ordinary_vert_clear_reverse_oracle::literal(depth, family,
                                                                                                    alias, true, masked)
                                                      : point_partial(depth, family, alias, true, masked);
                            auto& l = d.layers[0];
                            auto a = decode_vector_line_archive(l);
                            auto b = ledger(l, a);
                            const auto out = run(l, a, scope(masked, b, mask), false, flags, {0}, b);
                            check(out.performed && out.erased_lines == 1,
                                  "Point admission retires original LC after retained copies");
                            check(out.changed == point_actual2_3_4.immediate &&
                                      out.context == point_actual2_3_4.context,
                                  "Point immediate and broad bounds match native original");
                            check(b.nodes == a.vertices.size() + a.scales.size() + a.subcurves.size() +
                                                 a.models.size() + a.crosspoints.size() + a.lines.size(),
                                  "Point ledger is actual surviving live node count");
                            check(a.high_water == std::array<int, 6>{7, 9, 4, 4, 5, 2},
                                  "every Point sparse pool H follows independent cursor arithmetic");
                            check(vector_line_plane_topology(l.planes[0]).models == std::vector<int>{2, 4},
                                  "fresh retained MCs keep creation order");
                            check(a.lines[0].index == 1 && a.lines[1].index == 2 &&
                                      a.lines[0].value.members[0].selector == 1 &&
                                      a.lines[1].value.members[0].selector == 1,
                                  "fresh LC selectors and physical occurrence order");
                            l.specific = encode_vector_line_archive(a);
                            if (encode_cel(d) != encode_cel(want))
                                std::cerr << "Point mismatch depth=" << depth << " family=" << family
                                          << " alias=" << alias << " mask=" << masked << " reverse=" << reverse
                                          << " flags=" << flags << '\n';
                            complete(d, want);
                        }
}
void scope_and_noops() {
    for (bool masked : {false, true})
        for (unsigned flags : {0x105u, 0x115u, 0x104u}) {
            auto d = point_partial(64, 0x22100000, 0x21210001, false, masked);
            const auto before = encode_cel(d);
            auto& l = d.layers[0];
            auto a = decode_vector_line_archive(l);
            auto b = ledger(l, a);
            auto selection = actual_mask(SelectionLayerState::Mask);
            const auto out = run(l, a, scope(masked, b, *selection.mask), false, flags, {0}, b);
            check(!out.performed && !out.erased_lines && out.changed == VectorBounds{} && out.context == VectorBounds{},
                  "ALL containment rejects partial LC before any Point/Whole edit");
            l.specific = encode_vector_line_archive(a);
            check(encode_cel(d) == before, "contain rejection preserves complete persistent CEL");
        }
    for (bool marks : {false, true})
        for (auto targets : {std::vector<std::size_t>{}, std::vector<std::size_t>{0}}) {
            auto d = whole(64, 0x24400000, 0x21220001, 1, false, true, false);
            const auto before = encode_cel(d);
            auto& l = d.layers[0];
            auto a = decode_vector_line_archive(l);
            auto b = ledger(l, a);
            const auto out = run(l, a, vector_probe_detail::Scope::rectangle({800, 800, 900, 900}), marks,
                                 marks ? 0x100 : 0x101, targets, b);
            check(!out.performed && !out.erased_lines && out.changed == VectorBounds{} && out.context == VectorBounds{},
                  "no mark / actual scope miss / empty array has false native BOOL");
            l.specific = encode_vector_line_archive(a);
            check(encode_cel(d) == before, "no-op preserves complete native storage");
        }
    // Actual Whole drops every admitted LC, whereas Point removes only its
    // intersecting spans. Both report the same original saved bbox.
    auto d = whole(64, 0x22100000, 0x21210001, 0, false, false, false);
    const auto want = whole(64, 0x22100000, 0x21210001, 0, true, false, false);
    auto& l = d.layers[0];
    auto a = decode_vector_line_archive(l);
    auto b = ledger(l, a);
    const auto out = run(l, a, vector_probe_detail::Scope::rectangle({0, 0, 128, 128}), false, 0x104, {0}, b);
    check(out.performed && out.erased_lines == 1, "actual ALL-contained Whole clears complete LC");
    l.specific = encode_vector_line_archive(a);
    complete(d, want);
}
void any_mark_and_missing_bbox() {
    auto d = two_model_whole(false);
    const auto want = two_model_whole(true);
    auto& l = d.layers[0];
    auto a = decode_vector_line_archive(l);
    auto b = ledger(l, a);
    const auto out = run(l, a, vector_probe_detail::Scope::rectangle({800, 800, 900, 900}), true, 0x304, {0}, b);
    check(out.performed && out.erased_lines == 1 && out.changed == marked_cleared0.immediate,
          "later MC mark selects entire LC; actual Scope and ALL do not restrict marks");
    l.specific = encode_vector_line_archive(a);
    complete(d, want);
    for (VectorBounds bounds : {VectorBounds{}, VectorBounds{9, 8, 3, 2}}) {
        auto missing = whole(64, 0x24400000, 0x21220001, 1, false, false);
        auto& owner = missing.layers[0];
        auto graph = decode_vector_line_archive(owner);
        graph.lines[0].value.archived_bounds = bounds;
        auto counts = ledger(owner, graph);
        const auto r = run(owner, graph, {}, true, 0x100, {0}, counts);
        check(r.performed && r.erased_lines == 1 && r.changed == VectorBounds{} && r.context == VectorBounds{},
              "marked Whole accepts zero/reversed source bbox without inventing geometry dirty");
        check(graph.lines.empty() && graph.models.empty() && counts.nodes == 0,
              "missing cached bounds do not block deep release");
    }
}
void multiple_explicit_planes() {
    auto d = whole(64, 0x24400000, 0x21220001, 1, false, true);
    d.layers[0].planes[1].common.flags[1] = 1;
    d.layers[0].current_plane = 1;
    auto want = d;
    const std::array<int, 6> h{4, 3, 2, 1, -1, 1};
    want.layers[0].specific = archive(Pools{}, h);
    want.layers[0].planes[0].specific = plane({}, {}, {});
    // The second owner carries the same independent section suffix bytes.
    want.layers[0].planes[1].specific = plane({}, {}, {});
    for (unsigned i = 0; i < 6; ++i)
        want.layers[0].runtime_vector_high_water[i] = h[i];
    auto& l = d.layers[0];
    auto a = decode_vector_line_archive(l);
    auto b = ledger(l, a);
    const auto out = run(l, a, {}, true, 0x100, {0, 1}, b);
    check(out.performed && out.erased_lines == 2 && out.changed == VectorBounds{15, 47, 402, 274} &&
              out.context == out.changed,
          "physical multiple-plane traversal aggregates original cached bounds");
    check(l.current_plane == 1, "explicit target publication preserves non-first active plane");
    check(b.nodes == 0, "multiple editors share live node ledger and current pool H");
    l.specific = encode_vector_line_archive(a);
    complete(d, want);
}
void source_and_retained_context() {
    auto selection = actual_mask(SelectionLayerState::Mask);
    for (int depth : {32, 64})
        for (bool masked : {false, true})
            for (bool reverse : {false, true}) {
                auto d = reverse
                             ? ordinary_vert_clear_reverse_oracle::literal(depth, 0x22100000, 0x21210001, false, masked)
                             : point_partial(depth, 0x22100000, 0x21210001, false, masked);
                const auto want =
                    reverse ? ordinary_vert_clear_reverse_oracle::literal(depth, 0x22100000, 0x21210001, true, masked)
                            : point_partial(depth, 0x22100000, 0x21210001, true, masked);
                auto& l = d.layers[0];
                auto a = decode_vector_line_archive(l);
                constexpr VectorBounds saved{120, 127, 140, 129};
                a.lines[0].value.archived_bounds = saved;
                auto b = ledger(l, a);
                const auto out = run(l, a, scope(masked, b, *selection.mask), false, 0x101, {0}, b);
                check(out.performed && out.changed == saved,
                      "immediate changed bounds retain exact admitted original LC cache");
                check(out.context == VectorBounds{-1, 126, 515, 131},
                      "broad context also unions every copied retained LC cache");
                l.specific = encode_vector_line_archive(a);
                complete(d, want);
            }
}
void rejection() {
    for (int kind = 0; kind < 12; ++kind) {
        const auto source = point_partial(64, 0x22100000, 0x21210001, false, false);
        const auto source_wire = encode_cel(source);
        auto candidate = source;
        auto& l = candidate.layers[0];
        auto a = decode_vector_line_archive(l);
        auto b = ledger(l, a);
        const auto graph_before = encode_vector_line_archive(a);
        const auto child_before = l.planes[0].specific;
        const auto old_h = l.runtime_vector_high_water;
        std::stop_source cancel;
        if (kind == 0)
            cancel.request_stop();
        if (kind == 1)
            b.work = capacity::counter;
        if (kind == 2)
            b.storage = capacity::bytes;
        if (kind == 3)
            b.wire = capacity::section;
        if (kind == 4)
            b.nodes = capacity::counter;
        if (kind == 5)
            b.refs = capacity::counter;
        if (kind == 9)
            l.planes[0].common.resolution = 1;
        if (kind == 10)
            l.family = 0x21200000;
        if (kind == 8)
            l.planes[0].common.resolution = 1;
        const auto targets = kind == 6   ? std::vector<std::size_t>{0, 999}
                             : kind == 7 ? std::vector<std::size_t>{0, 0}
                                         : std::vector<std::size_t>{0};
        bool rejected{};
        try {
            (void)run(l, a, vector_probe_detail::Scope::rectangle({128, 112, 256, 144}), false,
                      kind == 8 ? 0x110 : 0x101, targets, b, cancel.get_token());
        } catch (const std::exception&) {
            rejected = true;
        }
        if (kind == 11) {
            check(!rejected, "ordinary valid candidate remains admitted");
            continue;
        }
        check(rejected, "stop, all operation ledgers, target ownership, metadata reject");
        check(encode_cel(source) == source_wire,
              "discarding any failed private candidate preserves entire source Document");
        if (kind <= 2 || kind == 6 || kind == 7 || kind == 8 || kind == 9 || kind == 10)
            check(encode_vector_line_archive(a) == graph_before && l.planes[0].specific == child_before &&
                      l.runtime_vector_high_water == old_h,
                  "complete admission failures precede geometry or cursor writes");
    }
}
}  // namespace
int main() {
    try {
        whole_cases();
        point_cases();
        scope_and_noops();
        any_mark_and_missing_bbox();
        multiple_explicit_planes();
        source_and_retained_context();
        rejection();
        std::cout << "PASS " << checks << " ordinary Vert Clear checks\n";
    } catch (const std::exception& e) {
        std::cerr << "FAIL after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
