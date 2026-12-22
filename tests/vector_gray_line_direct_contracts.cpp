#include "vector_load_expectations.hpp"
#include "vector_gray_line_direct_fixture.hpp"
#include "../src/vector/edit/vector_gray_line_direct.hpp"
#include "../src/vector/edit/vector_graph_edit.hpp"
#include <iostream>

namespace {
using namespace gray_line_oracle;
unsigned checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
struct Ledger {
    std::uint64_t wire{}, nodes{}, refs{}, storage{}, work{};
};
void counts(const VectorLineArchive& a, const Layer& layer, Ledger& r) {
    r.wire += layer.specific.size();
    r.nodes += a.vertices.size() + a.scales.size() + a.subcurves.size() + a.models.size() + a.crosspoints.size() +
               a.lines.size();
    for (const auto& v : a.vertices)
        r.refs += v.value.subcurves.size();
    for (const auto& s : a.subcurves)
        r.refs += s.value.scales.size();
    for (const auto& m : a.models) {
        r.refs += m.value.subcurves.size();
        for (int id : m.value.crosspoints)
            r.refs += id >= 0;
    }
    for (const auto& l : a.lines)
        r.refs += l.value.members.size();
    for (const auto& p : layer.planes) {
        r.wire += p.specific.size();
        if ((p.family & 0x00f00000u) == 0x00200000u) {
            const auto t = vector_line_plane_topology(p);
            r.refs += t.vertices.size() + t.models.size() + t.lines.size();
        } else if ((p.family & 0x0f000000u) == 0x01000000u)
            r.refs += vector_line_plane_references(p).size();
    }
}
retas::vector_gray_detail::GrayDirectResult apply(DocumentData& d, bool skip, bool force, Ledger& ledger,
                                                  std::stop_token stop = {}) {
    auto& l = d.layers[0];
    VectorPaintArchive paint;
    VectorLineArchive line;
    VectorPaintArchive* p = nullptr;
    if (l.family == 0x21200000 || l.family == 0x20800000) {
        paint = decode_vector_paint_archive(l);
        p = &paint;
    } else
        line = decode_vector_line_archive(l);
    auto& a = p ? p->base : line;
    counts(a, l, ledger);
    retas::vector_graph_detail::Editor e(a, p, l, std::size_t(l.current_plane), ledger.wire, ledger.nodes, ledger.refs,
                                         ledger.storage, ledger.work, stop);
    const auto result = retas::vector_gray_detail::gray_direct(e, gray_color, skip, force);
    l.specific = p ? encode_vector_paint_archive(paint) : encode_vector_line_archive(line);
    return result;
}
void exact(const DocumentData& got, const DocumentData& want) {
    check(encode_cel(got) == encode_cel(want), "whole CEL matches independent native graph/CP/H/suffix literal");
    check(got.layers[0].runtime_vector_high_water == want.layers[0].runtime_vector_high_water,
          "complete live allocator H matches oracle");
    for (int depth : {32, 64}) {
        const auto g = got.composite(depth), w = want.composite(depth);
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 64; ++x)
                check(g.pixel(x, y) == w.pixel(x, y), "normal Document consumer pixels match independent literal");
    }
    const auto reopened = decode_cel(encode_cel(got));
    check(encode_cel(reopened) == retas_test::load_expectation::file(encode_cel(want)),
          "whole result reopens as expected");
}
void cases() {
    for (int depth : {32, 64})
        for (Owner owner : {Owner::Vert2121, Owner::Vert2122, Owner::PaintPure, Owner::SelectPure})
            for (bool alias : {false, true}) {
                if (!pure(owner) && alias)
                    continue;
                const auto change_alias = [&](DocumentData d) {
                    if (alias)
                        d.layers[0].planes[1].family = 0x21110001;
                    return d;
                };
                for (std::uint64_t color : {old_color, gray_color}) {
                    auto d = change_alias(direct(depth, owner, false, color));
                    const auto want = change_alias(direct(depth, owner, true, color));
                    Ledger ledger;
                    const auto r = apply(d, false, false, ledger);
                    check(r.performed && r.changed == direct_changed && r.context == direct_context,
                          "marked direct exact native context and changed bounds");
                    exact(d, want);
                }
                for (bool reverse : {false, true}) {
                    auto d = change_alias(reverse ? reversed(depth, owner, false) : all_marked(depth, owner, false));
                    const auto want =
                        change_alias(reverse ? reversed(depth, owner, true) : all_marked(depth, owner, true));
                    Ledger ledger;
                    const auto r = apply(d, false, false, ledger);
                    check(r.performed && r.context == direct_context &&
                              r.changed == (reverse ? direct_changed : direct_context),
                          "all-marked and reverse-direction prepass exact native bounds");
                    exact(d, want);
                }
                {
                    auto d = change_alias(mixed(depth, owner, false));
                    const auto want = change_alias(mixed(depth, owner, true));
                    Ledger ledger;
                    const auto r = apply(d, false, false, ledger);
                    check(r.performed && r.changed == direct_changed && r.context == direct_context,
                          "mixed incoming/previous selectors preserve separate endpoint direction");
                    exact(d, want);
                }
                {
                    auto d = change_alias(mixed_cache(depth, owner, false));
                    const auto want = change_alias(mixed_cache(depth, owner, true));
                    Ledger ledger;
                    const auto r = apply(d, false, false, ledger);
                    check(r.performed && r.changed == direct_changed && r.context == direct_context,
                          "mixed endpoint repair and outgoing SC cache selectors remain independent");
                    exact(d, want);
                }
                {
                    auto d = change_alias(direct(depth, owner, false));
                    auto want = change_alias(direct(depth, owner, true));
                    auto& l = want.layers[0];
                    if (pure(owner)) {
                        auto a = decode_vector_paint_archive(l);
                        for (auto& line : a.base.lines)
                            line.value.color = gray_color;
                        l.specific = encode_vector_paint_archive(a);
                    } else {
                        auto a = decode_vector_line_archive(l);
                        for (auto& line : a.lines)
                            line.value.color = gray_color;
                        l.specific = encode_vector_line_archive(a);
                    }
                    Ledger ledger;
                    const auto r = apply(d, false, true, ledger);
                    check(r.performed && r.changed == direct_context && r.context == direct_context,
                          "force-all still runs the independently enabled partition prepass");
                    exact(d, want);
                }
                for (bool skip : {false, true})
                    for (bool force : {false, true})
                        for (unsigned marks : {0u, 6u, 15u}) {
                            if (!skip && marks != 0)
                                continue;
                            auto d = change_alias(direct(depth, owner, false, old_color, marks));
                            auto want = d;
                            const bool performed = force || marks != 0;
                            if (performed)
                                want = color_only(want);
                            Ledger ledger;
                            const auto r = apply(d, skip, force, ledger);
                            check(r.performed == performed,
                                  "force and any-mark gates preserve native BOOL including same-valued writes");
                            check(r.context == (skip && performed ? direct_context : VectorBounds{}),
                                  "skip alone publishes color bounds to context");
                            exact(d, want);
                        }
            }
}
void failures() {
    for (int mode = 0; mode < 6; ++mode) {
        auto d = direct(64, Owner::Vert2121, false);
        const auto bytes = encode_cel(d);
        Ledger ledger;
        std::stop_source stop;
        if (mode == 0)
            stop.request_stop();
        if (mode == 1)
            ledger.storage = std::uint64_t(PTRDIFF_MAX);
        if (mode == 2)
            ledger.work = UINT64_MAX;
        Ledger initial;
        counts(decode_vector_line_archive(d.layers[0]), d.layers[0], initial);
        if (mode == 3)
            ledger.nodes = UINT64_MAX - initial.nodes;
        if (mode == 4)
            ledger.refs = UINT64_MAX - initial.refs;
        if (mode == 5)
            ledger.wire = UINT32_MAX - initial.wire;
        bool failed = false;
        try {
            (void)apply(d, false, false, ledger, stop.get_token());
        } catch (const std::exception&) {
            failed = true;
        }
        // This private leaf may edit its candidate before a later budget failure;
        // only the caller's Document transaction promises atomic publication.
        check(failed, "cancellation or overflow rejects the candidate");
        if (mode == 0 || mode == 1 || mode == 2)
            check(encode_cel(d) == bytes, "early cancel/storage/work gate leaves owner source intact");
    }
}
}  // namespace
int main() {
    try {
        cases();
        failures();
        std::cout << checks << " GrayLine direct checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
