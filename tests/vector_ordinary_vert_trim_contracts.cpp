#include "vector_load_expectations.hpp"
#include "../src/vector/edit/vector_ordinary_vert_clear.hpp"
#include "vector_ordinary_vert_trim_fixture.hpp"
#include <iostream>

namespace {
using namespace retas;
using namespace vert_trim_oracle;
std::size_t checks{};
void check(bool value, const char* text) {
    ++checks;
    if (!value)
        throw std::runtime_error(text);
}
struct Ledger {
    std::uint64_t wire{}, nodes{}, refs{}, storage{}, work{};
};
Ledger ledger(const Layer& l, const VectorLineArchive& a) {
    Ledger b;
    b.wire = l.specific.size();
    for (const auto& p : l.planes)
        b.wire += p.specific.size();
    b.nodes = a.vertices.size() + a.scales.size() + a.subcurves.size() + a.models.size() + a.crosspoints.size() +
              a.lines.size();
    for (const auto& v : a.vertices)
        b.refs += v.value.subcurves.size();
    for (const auto& s : a.subcurves)
        b.refs += s.value.scales.size();
    for (const auto& m : a.models)
        b.refs += m.value.subcurves.size() + std::ranges::count_if(m.value.crosspoints, [](int id) { return id >= 0; });
    for (const auto& v : a.lines)
        b.refs += v.value.members.size();
    for (const auto& p : l.planes) {
        const auto t = vector_line_plane_topology(p);
        b.refs += t.vertices.size() + t.models.size() + t.lines.size();
    }
    return b;
}
vector_clear_detail::ClearResult run(Layer& l, VectorLineArchive& a, const vector_probe_detail::Scope& scope,
                                     bool marked, unsigned flags, Ledger& b,
                                     const std::vector<std::size_t>& planes = {0}, std::stop_token stop = {}) {
    return vector_clear_detail::clear_ordinary_vert_lines(a, l, planes, scope, marked, flags, b.wire, b.nodes, b.refs,
                                                          b.storage, b.work, stop);
}
void complete(const DocumentData& got, const DocumentData& want) {
    check(encode_cel(got) == encode_cel(want), "full CEL/CP/cache/suffix/order equals independent native literal");
    const auto& l = got.layers[0];
    const auto& expected = want.layers[0];
    check(l.runtime_vector_high_water == expected.runtime_vector_high_water, "complete runtime native poolH");
    const auto saved = encode_cel(got);
    const auto reopened = decode_cel(saved);
    check(encode_cel(reopened) == retas_test::load_expectation::file(saved), "full saved CEL reopens byte exactly");
    check(!got.has_unrendered_content() && !reopened.has_unrendered_content(),
          "normal complete Document consumer admission");
    // All source alphas are0. This independent whole-image assertion proves
    // consumer acceptance, not native pixel parity or geometry equality alone.
    for (const auto* d : {&got, &reopened}) {
        const auto r = d->composite(d->layers[0].common.depth);
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 64; ++x)
                check(r.pixel(x, y) == Pixel{}, "complete independent alpha0 consumer raster");
    }
}
void paired() {
    BinaryMask mask(64, 32);
    for (int y = 7; y < 10; ++y)
        for (int x = 14; x < 16; ++x)
            mask.set(x, y);
    for (int depth : {32, 64})
        for (unsigned root : {0x22100000u, 0x24400000u, 0x20000200u})
            for (unsigned alias : {0x21210001u, 0x21220001u})
                for (int forward : {0, 1})
                    for (bool visible : {false, true})
                        for (bool same : {false, true})
                            for (bool masked : {false, true})
                                for (bool marks : {false, true})
                                    for (unsigned high : {0x100u, 0x200u, 0x300u}) {
                                        if (same && !visible)
                                            continue;
                                        auto d = fixture(depth, root, alias, forward, false, visible, marks, same);
                                        const auto want =
                                            fixture(depth, root, alias, forward, true, visible, marks, same);
                                        // A busy visible unmarked peer is included by the native peer scan.
                                        if (!same) {
                                            d.layers[0].planes[1].common.flags[0] = 1;
                                        }
                                        auto expected = want;
                                        if (!same)
                                            expected.layers[0].planes[1].common.flags[0] = 1;
                                        auto& l = d.layers[0];
                                        auto a = decode_vector_line_archive(l);
                                        auto b = ledger(l, a);
                                        const auto refs = b.refs;
                                        const auto scope =
                                            masked ? vector_probe_detail::Scope::masked(mask, 16, {0, 0},
                                                                                        Rect{14, 7, 2, 3}, {b.work, {}})
                                                   : vector_probe_detail::Scope::rectangle({224, 112, 256, 160});
                                        const auto out = run(l, a, scope, marks, high | 0x10u | (marks ? 4u : 0u), b);
                                        check(out.performed && out.erased_lines == 1,
                                              "ANY mark or actual scope admits sourceLC before paired replay");
                                        check(out.changed == VectorBounds{-2, 126, 515, 131} &&
                                                  out.context == out.changed,
                                              "immediate saved source and retained full cache context");
                                        check(b.nodes == a.vertices.size() + a.scales.size() + a.subcurves.size() +
                                                             a.models.size() + a.crosspoints.size() + a.lines.size(),
                                              "deep native release leaves actual live node ledger");
                                        check(b.refs >= refs,
                                              "reference ledger is cumulative across copy then retirement");
                                        check(std::ranges::find(a.lines, 0, &VectorPoolRecord<VectorLine>::index) ==
                                                  a.lines.end(),
                                              "original source LC always retires");
                                        l.specific = encode_vector_line_archive(a);
                                        complete(d, expected);
                                    }
}
void inactive_and_miss() {
    BinaryMask bits(64, 32);
    bits.set(50, 25);
    for (int depth : {32, 64})
        for (unsigned root : {0x22100000u, 0x24400000u, 0x20000200u})
            for (unsigned alias : {0x21210001u, 0x21220001u})
                for (int forward : {0, 1})
                    for (int mode : {0, 1, 2}) {
                        auto d = marked_inactive_scope(depth, root, alias, forward, false);
                        const auto want = mode ? marked_scope_miss(depth, root, alias, forward, true)
                                               : marked_inactive_scope(depth, root, alias, forward, true);
                        auto& l = d.layers[0];
                        auto a = decode_vector_line_archive(l);
                        auto b = ledger(l, a);
                        const auto scope = mode == 0   ? vector_probe_detail::Scope{}
                                           : mode == 1 ? vector_probe_detail::Scope::rectangle({800, 400, 816, 416})
                                                       : vector_probe_detail::Scope::masked(
                                                             bits, 16, {0, 0}, Rect{50, 25, 1, 1}, {b.work, {}});
                        const auto out = run(l, a, scope, true, 0x314, b);
                        check(out.performed && out.erased_lines == 1,
                              "marked source admits regardless of actual miss/ALL");
                        check(out.changed == VectorBounds{-2, 126, 515, 131} && out.context == out.changed,
                              "inactive scope history gate remains separate from saved source damage");
                        check(vector_line_plane_topology(l.planes[0]).lines.size() == unsigned(mode != 0),
                              "inactive deepdeletes; actual miss keeps fresh whole LC");
                        l.specific = encode_vector_line_archive(a);
                        complete(d, want);
                    }
}
void priority_and_noops() {
    for (bool marked : {false, true})
        for (unsigned flags : {0x110u, 0x114u}) {
            auto d = fixture(64, 0x22100000, 0x21210001, 1, false, true, false, false);
            const auto before = encode_cel(d);
            auto& l = d.layers[0];
            auto a = decode_vector_line_archive(l);
            auto b = ledger(l, a);
            const auto out = run(l, a,
                                 vector_probe_detail::Scope::rectangle(marked ? VectorBounds{224, 112, 256, 160}
                                                                              : VectorBounds{800, 400, 816, 416}),
                                 marked, flags, b);
            check(!out.performed && !out.erased_lines, "unmarked source or actual scope miss skips admission");
            l.specific = encode_vector_line_archive(a);
            check(encode_cel(d) == before, "nonadmission preserves entire CEL");
        }
    for (unsigned flags : {0x111u, 0x211u, 0x311u, 0x115u}) {
        auto d = point_partial(64, 0x22100000, 0x21210001, false, false);
        auto& l = d.layers[0];
        auto a = decode_vector_line_archive(l);
        auto b = ledger(l, a);
        const auto out = run(l, a, vector_probe_detail::Scope::rectangle({128, 112, 256, 144}), false, flags, b);
        if (flags & 4) {
            check(!out.performed, "Point ALL nonadmission takes priority over Trim");
            continue;
        }
        const auto want = point_partial(64, 0x22100000, 0x21210001, true, false);
        l.specific = encode_vector_line_archive(a);
        complete(d, want);
    }
}
void exact_tie() {
    for (int depth : {32, 64})
        for (unsigned root : {0x22100000u, 0x24400000u, 0x20000200u})
            for (unsigned alias : {0x21210001u, 0x21220001u}) {
                auto d = ordinary_boundary_tie(depth, root, alias, false);
                const auto want = ordinary_boundary_tie(depth, root, alias, true);
                auto& l = d.layers[0];
                auto a = decode_vector_line_archive(l);
                auto b = ledger(l, a);
                const auto out = run(l, a, vector_probe_detail::Scope::rectangle({128, 112, 256, 160}), true, 0x110, b);
                check(out.performed && out.erased_lines == 1, "exact ordinary/code2tie still admits marked source");
                check(vector_line_plane_topology(l.planes[0]).lines == std::vector<int>{3},
                      "ordinary key overwrites peer and extends selection to source start");
                l.specific = encode_vector_line_archive(a);
                complete(d, want);
            }
}
void shared_endpoint_and_carry() {
    for (int depth : {32, 64})
        for (unsigned root : {0x22100000u, 0x24400000u, 0x20000200u})
            for (unsigned alias : {0x21210001u, 0x21220001u})
                for (bool reverse_last : {false, true}) {
                    auto d = multi_member_miss(depth, root, alias, reverse_last, false);
                    const auto want = multi_member_miss(depth, root, alias, reverse_last, true);
                    auto& l = d.layers[0];
                    auto a = decode_vector_line_archive(l);
                    auto b = ledger(l, a);
                    const auto out =
                        run(l, a, vector_probe_detail::Scope::rectangle({800, 400, 816, 416}), true, 0x314, b);
                    check(out.performed && out.erased_lines == 1,
                          "only later sourceMC mark admits whole multiMC even actual misses");
                    check(a.vertices.size() == 3 && a.vertices[1].value.subcurves == std::vector<int>{2, 3},
                          "directed copies carry one fresh shared endpoint across forward/reverse MCs");
                    const auto& members = a.lines.back().value.members;
                    check(members.size() == 2 && members[0].model == 2 && members[1].model == 3 &&
                              members[0].selector == 1 && members[1].selector == 1,
                          "fresh multiMC line preserves logical order with selector1");
                    l.specific = encode_vector_line_archive(a);
                    complete(d, want);
                }
}
void failure() {
    const auto original = fixture(64, 0x22100000, 0x21210001, 1, false, true, true, false);
    const auto original_wire = encode_cel(original);
    auto working = original;
    auto graph = decode_vector_line_archive(working.layers[0]);
    auto used = ledger(working.layers[0], graph);
    const auto area = vector_probe_detail::Scope::rectangle({224, 112, 256, 160});
    check(run(working.layers[0], graph, area, true, 0x110, used, {0}).performed,
          "measure a completed single-plane trim");
    for (int kind = 0; kind < 14; ++kind) {
        auto candidate = original;
        auto& l = candidate.layers[0];
        auto a = decode_vector_line_archive(l);
        auto b = ledger(l, a);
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
        if (kind == 6)
            l.planes[1].common.resolution = 1;
        if (kind == 7) {
            l.planes[1].common.flags[1] = 0;
            l.planes[1].common.resolution = 1;
        }
        // All selected targets must preflight before even the first source edit.
        const auto planes = kind == 7   ? std::vector<std::size_t>{0, 1}
                            : kind == 8 ? std::vector<std::size_t>{0, 999}
                                        : std::vector<std::size_t>{0};
        if (kind == 9)
            b.nodes = capacity::counter - 1;
        if (kind == 10)
            b.refs = capacity::counter - 1;
        if (kind == 11)
            b.wire = capacity::section - 128;
        if (kind == 12)
            b.storage = capacity::bytes - used.storage + 1;
        if (kind == 13)
            b.nodes = capacity::counter - 13;
        const auto before = encode_vector_line_archive(a);
        const auto plane_before = l.planes[0].specific;
        const auto old_h = l.runtime_vector_high_water;
        bool rejected{};
        try {
            (void)run(l, a, vector_probe_detail::Scope::rectangle({224, 112, 256, 160}), true, 0x110, b, planes,
                      cancel.get_token());
        } catch (const std::exception&) {
            rejected = true;
        }
        check(rejected, "stop/input/allocation/peer/later-selected-plane budget or ownership rejects");
        check(encode_cel(original) == original_wire,
              "failed private candidate is discarded, original complete Document survives");
        if (kind <= 2 || kind == 6 || kind == 7 || kind == 8)
            check(encode_vector_line_archive(a) == before && l.planes[0].specific == plane_before &&
                      l.runtime_vector_high_water == old_h,
                  "all-target admission rejects before any pool/owner mutation");
        if (kind == 13)
            check(a.lines[0].value.members.size() > 1, "node budget exhaustion occurs after at least one source split");
        if (kind == 9 || kind == 10 || kind == 11)
            check(encode_vector_line_archive(a) != before,
                  "allocation-bound failure occurs after candidate editing starts");
    }
    // A later plane can fail after the first plane has published into the
    // private candidate. The public caller must discard that entire candidate.
    auto later_original = original;
    auto initial = decode_vector_line_archive(later_original.layers[0]);
    initial.models[1].value.flags |= 0x10000;
    later_original.layers[0].specific = encode_vector_line_archive(initial);
    const auto untouched = encode_cel(later_original);
    auto candidate = later_original;
    auto& l = candidate.layers[0];
    auto a = decode_vector_line_archive(l);
    auto b = ledger(l, a);
    auto complete_owner = l;
    auto complete_graph = a;
    auto both = b;
    check(run(complete_owner, complete_graph, area, true, 0x110, both, {0, 1}).performed,
          "measure both selected planes");
    b.storage = capacity::bytes - both.storage + 1;
    bool rejected{};
    try {
        (void)run(l, a, vector_probe_detail::Scope::rectangle({224, 112, 256, 160}), true, 0x110, b, {0, 1});
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, "shared storage budget rejects later selected plane");
    check(vector_line_plane_topology(l.planes[0]).lines == std::vector<int>{3, 4},
          "first selected plane completed before later plane failed");
    check(encode_cel(later_original) == untouched,
          "discarding later-plane failure preserves complete original owner/geometry/H");
}
}  // namespace
int main() {
    try {
        paired();
        inactive_and_miss();
        priority_and_noops();
        exact_tie();
        shared_endpoint_and_carry();
        failure();
        std::cout << "PASS " << checks << " ordinary Vert Trim checks\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
