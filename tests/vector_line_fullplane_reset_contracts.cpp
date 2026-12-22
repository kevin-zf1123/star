#include "../src/document/modal_document_guard.hpp"
#include "vector_load_expectations.hpp"
#include "vector_line_fullplane_reset_fixture.hpp"
#include "../src/vector/edit/vector_graph_edit.hpp"
#include "../src/vector/edit/vector_line_fullplane_reset.hpp"
#include "../src/vector/edit/vector_native_line_release.hpp"
#include "retas/vector_color_metadata.hpp"
#include <iostream>

namespace {
using namespace retas;
unsigned checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
struct Ledger {
    std::uint64_t wire{}, nodes{}, refs{}, storage{}, work{};
};
void count(const VectorLineArchive& a, const Layer& l, Ledger& b) {
    b.wire += l.specific.size();
    b.nodes += a.vertices.size() + a.scales.size() + a.subcurves.size() + a.models.size() + a.crosspoints.size() +
               a.lines.size();
    for (const auto& v : a.vertices)
        b.refs += v.value.subcurves.size();
    for (const auto& s : a.subcurves)
        b.refs += s.value.scales.size();
    for (const auto& m : a.models) {
        b.refs += m.value.subcurves.size();
        for (int cp : m.value.crosspoints)
            b.refs += cp >= 0;
    }
    for (const auto& lc : a.lines)
        b.refs += lc.value.members.size();
    for (const auto& p : l.planes) {
        b.wire += p.specific.size();
        const auto t = vector_line_plane_topology(p);
        b.refs += t.vertices.size() + t.models.size() + t.lines.size();
    }
}
vector_clear_detail::ResetResult apply(DocumentData& d, std::size_t plane, Ledger& b, std::stop_token stop = {}) {
    auto& l = d.layers[0];
    auto a = decode_vector_line_archive(l);
    count(a, l, b);
    vector_graph_detail::Editor e(a, nullptr, l, plane, b.wire, b.nodes, b.refs, b.storage, b.work, stop);
    const auto result = vector_clear_detail::reset_full_plane(e, plane);
    l.specific = encode_vector_line_archive(a);
    return result;
}
void exact(const DocumentData& got, const DocumentData& wanted) {
    check(encode_cel(got) == encode_cel(wanted), "complete reset CEL matches independent native literal");
    check(got.layers[0].runtime_vector_high_water == wanted.layers[0].runtime_vector_high_water,
          "all warm runtime H values match independent literal");
    const auto reopened = decode_cel(encode_cel(got));
    check(encode_cel(reopened) == retas_test::load_expectation::file(encode_cel(wanted)),
          "whole reset CEL reopens losslessly");
    check(!got.has_unrendered_content(), "reset result is admitted by actual ordinary stored consumer");
    for (int depth : {32, 64}) {
        const auto output = got.composite(depth);
        for (int y = 0; y < 24; ++y)
            for (int x = 0; x < 32; ++x)
                check(output.pixel(x, y) == Pixel{}, "all reset pixels are independently transparent white");
    }
}
void literal_cases() {
    using namespace fullplane_oracle;
    for (int depth : {32, 64})
        for (unsigned root : {0x22100000u, 0x24400000u, 0x20000200u})
            for (unsigned alias : {0x21210001u, 0x21220001u}) {
                for (int selector : {0, 1})
                    for (bool orphan : {false, true}) {
                        auto d = simple::document_literal(depth, root, alias, selector, false, orphan);
                        const auto wanted = simple::document_literal(depth, root, alias, selector, true, orphan);
                        Ledger b;
                        const auto r = apply(d, 0, b);
                        check(r.performed && r.erased_lines == 1 && r.context == VectorBounds{15, 47, 114, 82},
                              "simple reset BOOL/count/positive saved bbox");
                        check(b.nodes == 0, "simple reset live node count becomes zero");
                        exact(d, wanted);
                        const auto bytes = encode_cel(d);
                        const auto h = d.layers[0].runtime_vector_high_water;
                        Ledger again;
                        const auto repeated = apply(d, 0, again);
                        check(repeated.performed && repeated.erased_lines == 0 && repeated.context == VectorBounds{},
                              "empty repeated reset retains native positive BOOL");
                        check(encode_cel(d) == bytes && d.layers[0].runtime_vector_high_water == h,
                              "repeated reset preserves complete empty graph and warm H");
                    }
                for (bool warm : {false, true})
                    for (int bbox_mode : {0, 1, 2, 3}) {
                        auto d = complex::document_literal(depth, root, alias, warm, false, bbox_mode);
                        const auto wanted = complex::document_literal(depth, root, alias, warm, true, bbox_mode);
                        Ledger b;
                        const auto r = apply(d, 0, b);
                        const VectorBounds box = bbox_mode == 0   ? VectorBounds{15, 47, 178, 82}
                                                 : bbox_mode == 3 ? VectorBounds{800, 800, 816, 816}
                                                                  : VectorBounds{};
                        check(r.performed && r.erased_lines == 2 && r.context == box,
                              "complex reset ignores zero/inverted bounds but retains wrong positive saved bounds");
                        check(b.nodes == 0, "complex reset releases every one of 26 live records");
                        exact(d, wanted);
                    }
            }
}
// Assemble both documents from independent literal graph records. Translation
// changes identity domains only; no deletion kernel constructs the wanted.
DocumentData siblings(bool first_empty, bool second_empty) {
    using namespace fullplane_oracle;
    auto d = complex::document_literal(64, 0x22100000, 0x21210001, false, first_empty, 0);
    auto sibling = complex::document_literal(64, 0x22100000, 0x21220001, false, second_empty, 0);
    auto a = decode_vector_line_archive(d.layers[0]), z = decode_vector_line_archive(sibling.layers[0]);
    constexpr int offset = 32;
    for (auto r : z.vertices) {
        r.index += offset;
        for (auto& id : r.value.subcurves)
            id += offset;
        a.vertices.push_back(r);
    }
    for (auto r : z.scales) {
        r.index += offset;
        a.scales.push_back(r);
    }
    for (auto r : z.subcurves) {
        r.index += offset;
        r.value.vertex_a += offset;
        r.value.vertex_b += offset;
        r.value.model += offset;
        for (auto& id : r.value.scales)
            id += offset;
        a.subcurves.push_back(r);
    }
    for (auto r : z.models) {
        r.index += offset;
        r.value.line += offset;
        for (auto& id : r.value.subcurves)
            id += offset;
        for (auto& id : r.value.crosspoints)
            id += offset;
        a.models.push_back(r);
    }
    for (auto r : z.crosspoints) {
        r.index += offset;
        a.crosspoints.push_back(r);
    }
    for (auto r : z.lines) {
        r.index += offset;
        for (auto& member : r.value.members)
            member.model += offset;
        a.lines.push_back(r);
    }
    auto p = sibling.layers[0].planes[0];
    auto t = vector_line_plane_topology(p);
    for (auto& id : t.vertices)
        id += offset;
    for (auto& id : t.models)
        id += offset;
    for (auto& id : t.lines)
        id += offset;
    Writer topology, lines, body;
    const auto ids = [](Writer& w, const std::vector<int>& list) {
        w.i32(int(list.size()));
        for (int id : list)
            w.i32(id);
    };
    ids(topology, t.vertices);
    ids(topology, t.models);
    topology.u8(0xa1);
    ids(lines, t.lines);
    lines.u8(0xb2);
    body.section(topology.data);
    body.section(lines.data);
    body.u8(0xc3);
    p.specific = body.data;
    p.common.flags[1] = 0;
    p.common.flags[2] = 0;
    d.layers[0].planes.push_back(p);
    d.layers[0].current_plane = 1;
    // Initial runtime H exceeds every live identity and remains unchanged under
    // both independent native release sequences; wire H is separately literal.
    for (unsigned i = 0; i < 6; ++i) {
        a.high_water[i] = 64 + int(i);
        d.layers[0].runtime_vector_high_water[i] = 64 + int(i);
    }
    d.layers[0].specific = encode_vector_line_archive(a);
    return d;
}
void shared_owner_cases() {
    auto d = siblings(false, false), wanted = siblings(true, false);
    const auto retained = d.layers[0].planes[1].specific;
    Ledger b;
    const auto r = apply(d, 0, b);
    check(r.performed && r.erased_lines == 2 && b.nodes == 26, "one selected sibling frees only its own 26 records");
    check(d.layers[0].current_plane == 1 && d.layers[0].planes[1].specific == retained,
          "explicit reset plane preserves active hidden sibling");
    check(encode_cel(d) == encode_cel(wanted) &&
              d.layers[0].runtime_vector_high_water == wanted.layers[0].runtime_vector_high_water,
          "complete sibling-retained CEL/H matches independent literal");
    for (int depth : {32, 64}) {
        const auto a = d.composite(depth), z = wanted.composite(depth);
        for (int y = 0; y < 24; ++y)
            for (int x = 0; x < 32; ++x)
                check(a.pixel(x, y) == z.pixel(x, y),
                      "normal consumer retained sibling pixels match independently authored graph");
    }
    auto& l = d.layers[0];
    auto a = decode_vector_line_archive(l);
    Ledger next;
    count(a, l, next);
    vector_graph_detail::Editor e(a, nullptr, l, 1, next.wire, next.nodes, next.refs, next.storage, next.work, {});
    const auto second = vector_clear_detail::reset_full_plane(e, 1);
    l.specific = encode_vector_line_archive(a);
    wanted = siblings(true, true);
    check(second.performed && second.erased_lines == 2 && next.nodes == 0,
          "second selected sibling empties remaining live records");
    exact(d, wanted);
}
void closed_cases() {
    using namespace fullplane_oracle;
    for (int depth : {32, 64})
        for (unsigned root : {0x22100000u, 0x24400000u, 0x20000200u})
            for (unsigned alias : {0x21210001u, 0x21220001u}) {
                auto d = simple::document_literal(depth, root, alias, 1, false, false);
                auto a = decode_vector_line_archive(d.layers[0]);
                a.vertices[0].value.subcurves.clear();
                a.vertices[2].value.subcurves = {0, 1};
                a.subcurves[1].value.vertex_b = 2;
                d.layers[0].specific = encode_vector_line_archive(a);
                check(!d.has_unrendered_content(), "valid two-SC closed source is admitted by actual stored consumer");
                auto wanted = simple::document_literal(depth, root, alias, 1, true, false);
                auto z = decode_vector_line_archive(wanted.layers[0]);
                // Endpoint V2 is freed only after its second incident node is removed,
                // then interior V1, then residual orphan V0: independent H=-1.
                z.high_water[0] = -1;
                wanted.layers[0].specific = encode_vector_line_archive(z);
                wanted.layers[0].runtime_vector_high_water[0] = -1;
                Ledger b;
                const auto r = apply(d, 0, b);
                check(r.performed && r.erased_lines == 1 && b.nodes == 0, "valid closed reset frees all its records");
                exact(d, wanted);
            }
}
void failures() {
    using namespace fullplane_oracle;
    for (int mode = 0; mode < 13; ++mode) {
        auto d = complex::document_literal(32, 0x22100000, 0x21210001, false, false, 0);
        Ledger b;
        std::stop_source stop;
        if (mode == 0)
            stop.request_stop();
        if (mode == 1)
            b.storage = std::uint64_t(PTRDIFF_MAX);
        if (mode == 2)
            b.work = UINT64_MAX;
        if (mode == 3)
            b.wire = UINT32_MAX;
        if (mode == 4)
            b.nodes = 4096;
        if (mode == 5)
            b.refs = 8192;
        if (mode == 4 || mode == 5) {
            const auto wanted = complex::document_literal(32, 0x22100000, 0x21210001, false, true, 0);
            const auto result = apply(d, 0, b);
            check(result.performed && result.erased_lines, "deletion releases records with a populated sibling ledger");
            exact(d, wanted);
            continue;
        }
        if (mode >= 6) {
            if (mode == 9)
                d = simple::document_literal(32, 0x22100000, 0x21210001, 1, false, false);
            auto a = decode_vector_line_archive(d.layers[0]);
            if (mode == 6)
                a.models[0].value.crosspoints[0] = a.models[1].value.crosspoints[0];
            if (mode == 7)
                a.vertices[4].value.subcurves.push_back(2);
            if (mode == 8)
                a.vertices[2].value.subcurves.push_back(3);
            if (mode == 9)
                a.models[0].value.subcurves = {1, 0};
            if (mode == 10)
                d.layers[0].runtime_vector_high_water[0] = 4;
            if (mode == 11) {
                a.subcurves[0].value.vertex_a = 1;
                auto& old = a.vertices[2].value.subcurves;
                old.erase(std::ranges::find(old, 0));
                a.vertices[1].value.subcurves.push_back(0);
            }
            if (mode == 12) {
                a.models[1].value.subcurves = {0};
                a.subcurves[0].value.vertex_b = 2;
                a.subcurves.erase(a.subcurves.begin() + 1);
                a.vertices[4].value.subcurves.clear();
                a.vertices[5].value.subcurves.clear();
            }
            d.layers[0].specific = encode_vector_line_archive(a);
        }
        const auto snapshot = modal_detail::frozen(d, {});
        const auto h = d.layers[0].runtime_vector_high_water;
        bool failed{};
        try {
            (void)apply(d, 0, b, stop.get_token());
        } catch (const std::exception&) {
            failed = true;
        }
        check(failed, "invalid topology/runtime H/resource/cancellation fails instead of publishing");
        check(modal_detail::data_same(d, snapshot) && d.layers[0].runtime_vector_high_water == h,
              "preflight failure preserves complete source and runtime H");
    }
    {
        auto d = complex::document_literal(32, 0x22100000, 0x21210001, false, true, 0);
        for (auto& h : d.layers[0].runtime_vector_high_water)
            h.reset();
        const auto wanted = d;
        Ledger b;
        const auto r = apply(d, 0, b);
        check(r.performed && !r.erased_lines && r.context == VectorBounds{} && b.nodes == 0,
              "freshly decoded empty target resets positively without live records");
        check(encode_cel(d) == encode_cel(wanted) &&
                  d.layers[0].runtime_vector_high_water == wanted.layers[0].runtime_vector_high_water,
              "empty reset does not manufacture touched pool H state");
    }
    {
        auto d = complex::document_literal(32, 0x22100000, 0x21210001, false, false, 0);
        auto p = d.layers[0].planes[0];
        Writer topology, lines, body;
        topology.i32(0);
        topology.i32(0);
        topology.u8(0xa1);
        lines.i32(0);
        lines.u8(0xb2);
        body.section(topology.data);
        body.section(lines.data);
        body.u8(0xc3);
        p.specific = body.data;
        d.layers[0].planes.push_back(p);
        auto a = decode_vector_line_archive(d.layers[0]);
        Ledger b;
        count(a, d.layers[0], b);
        auto& l = d.layers[0];
        vector_graph_detail::Editor e(a, nullptr, l, 0, b.wire, b.nodes, b.refs, b.storage, b.work, {});
        bool failed{};
        try {
            (void)vector_clear_detail::reset_full_plane(e, 1);
        } catch (const std::exception&) {
            failed = true;
        }
        check(failed, "explicit plane mismatch is rejected before edits");
    }
}
}  // namespace
int main() {
    try {
        literal_cases();
        shared_owner_cases();
        closed_cases();
        failures();
        std::cout << checks << " FullPlane Vert reset checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
