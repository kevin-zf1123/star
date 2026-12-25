#include "vector_load_expectations.hpp"
#include "retas/line_color.hpp"
#include "retas/capacity.hpp"
#include "retas/vector_color_metadata.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "vector_line_color_cut_numeric_fixture.hpp"
#include "vector_line_color_currency_fixture.hpp"
#include <algorithm>
#include "../src/vector/edit/vector_line_color_face_cut.hpp"
#include "../src/vector/vector_material_edit.hpp"
#include "../src/vector/edit/vector_line_color_cut.hpp"
#include <atomic>
#include <thread>
#if defined(__APPLE__)
#include <mach/mach.h>
#include <pthread.h>
#endif
#include <iostream>

namespace {
using namespace retas;
using namespace retas_test;
int checks{};
void check(bool b, const char* why) {
    ++checks;
    if (!b)
        throw std::runtime_error(why);
}
bool undo(Document& d) {
    if (!d.can_undo())
        return false;
    d.undo();
    return true;
}
bool redo(Document& d) {
    if (!d.can_redo())
        return false;
    d.redo();
    return true;
}
LineColorSettings whole() {
    LineColorSettings s;
    s.whole_vector = 1;
    return s;
}
void active_busy_cases() {
    for (int depth : {32, 64})
        for (bool face : {false, true})
            for (int busy : {0, 1, 2}) {
                auto source = decode_cel(face ? vector_paint_fixture(depth, 0x21200000) : vector_line_fixture(depth));
                source.active_plane()->common.flags[0] = busy;
                const auto before = encode_cel(source);
                auto expected = source;
                if (face) {
                    auto archive = decode_vector_paint_archive(expected.layers[0]);
                    archive.faces[0].value.color =
                        (archive.faces[0].value.color & 0xffff000000000000ull) | 0x0000abcd23451234ull;
                    expected.layers[0].specific = encode_vector_paint_archive(archive);
                } else {
                    auto archive = decode_vector_line_archive(expected.layers[0]);
                    archive.lines[0].value.color = 0xffffabcd23451234ull;
                    expected.layers[0].specific = encode_vector_line_archive(archive);
                }
                Document document(source);
                const auto result = execute_line_color_tool(document, {0x1234, 0x2345, 0xabcd, 0x9876}, whole(),
                                                            face ? Rect{12, 12, 1, 1} : Rect{15, 7, 1, 2});
                check(result.handled && result.performed && result.storage_changed && result.history_recorded &&
                          result.changed_records == 1,
                      "WholeVector LC and Face accept active busy values0/1/2 independently of owner gate");
                check(document.data.active_plane()->common.flags[0] == busy &&
                          encode_cel(document.data) == encode_cel(expected),
                      "active busy lane and unrelated CEL bytes survive accepted recoloring");
                check(undo(document) && encode_cel(document.data) == before && redo(document) &&
                          encode_cel(document.data) == encode_cel(expected),
                      "active-busy accepted edit retains complete Undo/Redo");
                for (int gate : {0, 1, 2, 3}) {
                    auto rejected = source;
                    if (gate < 2)
                        rejected.layers[0].common.flags[0] = gate + 1;
                    else if (gate == 2)
                        rejected.active_plane()->common.flags[1] = 0;
                    else
                        rejected.active_plane()->common.opacity_mode = 4;
                    Document blocked(rejected);
                    const auto bytes = encode_cel(rejected);
                    const auto result = execute_line_color_tool(blocked, Pixel::rgba8(255, 0, 0), whole());
                    check(!result.handled && !result.performed && !result.history_recorded && !blocked.can_undo() &&
                              encode_cel(blocked.data) == bytes,
                          "owner busy, hidden active and mode4 remain atomic LCOL rejections");
                }
            }
}
void line_cases() {
    for (int depth : {32, 64})
        for (auto owner : {0x22100000u, 0x24400000u, 0x20000200u})
            for (auto tag : {0x21110001u, 0x21120001u, 0x21210001u}) {
                Document d(decode_cel(vector_line_fixture(depth, owner, tag)));
                const auto source = encode_cel(d.data);
                auto a = decode_vector_line_archive(d.data.layers[0]);
                a.lines[0].value.color = 0xffffabcd23451234ull;
                auto expected = d.data;
                expected.layers[0].specific = encode_vector_line_archive(a);
                d.set_region_selection(rectangle_selection({3, 3, 2, 2}, {}, {32, 24}));
                const auto selection = d.region_selection;
                const auto r = execute_line_color_tool(d, {0x1234, 0x2345, 0xabcd, 0x1000}, whole(), Rect{15, 7, 1, 2});
                check(
                    r.handled && r.performed && r.storage_changed && r.history_recorded && r.changed_records == 1 &&
                        !r.changed_pixels && r.dirty == Rect{5, 5, 22, 6},
                    "native WholeVector line rewrite forces full16 alpha, retains lowRGB bits and expands saved bounds with truncation plus2");
                check(
                    encode_cel(d.data) == encode_cel(expected) && d.region_selection.state == selection.state &&
                        d.region_selection.bounds == selection.bounds,
                    "whole-line color edits preserve every topology/cache/suffix/common color and current selection field");
                check(undo(d) && encode_cel(d.data) == source && redo(d) && encode_cel(d.data) == encode_cel(expected),
                      "whole-line recolor is one complete reversible native document candidate");
                const auto same = execute_line_color_tool(d, {0x1234, 0x2345, 0xabcd, 0}, whole());
                check(same.performed && same.history_recorded && !same.storage_changed && !same.changed_records &&
                          encode_cel(d.data) == encode_cel(expected),
                      "native accepted equal-color LC still performs and owns an Undo entry");
                check(undo(d) && encode_cel(d.data) == encode_cel(expected) && undo(d) && encode_cel(d.data) == source,
                      "equal-color history item is distinct from the preceding real edit");
            }
    for (int depth : {32, 64})
        for (auto owner : {0x21200000u, 0x20800000u}) {
            Document d(vector_paint_line_fixture(depth, owner, 0x21120001));
            const auto old = decode_vector_paint_archive(d.data.layers[0]);
            auto a = old;
            a.base.lines[0].value.color = 0xffff00000000ffffull;
            auto wanted = d.data;
            wanted.layers[0].specific = encode_vector_paint_archive(a);
            const auto r = execute_line_color_tool(d, Pixel::rgba8(255, 0, 0), whole());
            check(r.performed && r.history_recorded && encode_cel(d.data) == encode_cel(wanted) &&
                      decode_vector_paint_archive(d.data.layers[0]).faces[0].value.color == old.faces[0].value.color,
                  "current Line in Paint/Select changes only LC color and leaves marked Face sibling untouched");
        }
    Document d(decode_cel(vector_line_fixture()));
    const auto old = encode_cel(d.data);
    auto a = decode_vector_line_archive(d.data.layers[0]);
    a.lines[0].value.archived_bounds = {-33, -17, 17, 1};
    a.models[0].value.scalars = {-16, -16, 17, 1, 0, 0, 0, 0};
    a.vertices[0].value.x = -16;
    a.vertices[0].value.y = -16;
    a.vertices[1].value.x = 16;
    a.vertices[1].value.y = 0;
    d.data.layers[0].specific = encode_vector_line_archive(a);
    const auto r = execute_line_color_tool(d, Pixel::rgba8(255, 0, 0), whole(), Rect{-2, -2, 4, 4});
    check(r.performed && r.dirty == Rect{-4, -3, 7, 5},
          "negative damage edges divide toward zero before applying native2 pixel padding");
    a = decode_vector_line_archive(d.data.layers[0]);
    a.models[0].value.scalars[0] = 1000;
    a.models[0].value.scalars[2] = 1100;
    d.data.layers[0].specific = encode_vector_line_archive(a);
    const auto stale = encode_cel(d.data);
    const auto miss = execute_line_color_tool(d, Pixel::rgba8(0, 255, 0), whole(), Rect{-2, -2, 4, 4});
    check(miss.handled && !miss.performed && !miss.history_recorded && encode_cel(d.data) == stale,
          "saved MC gate can reject visible SC without rewriting geometry caches");
    BinaryMask mask(32, 24);
    mask.set(16, 8);
    Document masked(decode_cel(vector_line_fixture()));
    const auto hit = execute_line_color_tool(masked, Pixel::rgba8(255, 0, 0), whole(), {}, &mask);
    check(hit.performed &&
              decode_vector_line_archive(masked.data.layers[0]).lines[0].value.color == 0xffff00000000ffffull,
          "native mask scope selects an intersecting entire LC from interior samples");
    (void)old;
}
void face_cases() {
    for (int depth : {32, 64})
        for (auto owner : {0x21200000u, 0x20800000u})
            for (auto tag : {0x22100001u, 0x22100002u})
                for (unsigned alpha : {0u, 0x1234u, 0xffffu}) {
                    Document d(decode_cel(vector_paint_fixture(depth, owner)));
                    d.data.layers[0].planes[0].family = tag;
                    auto a = decode_vector_paint_archive(d.data.layers[0]);
                    a.faces[0].value.color = (std::uint64_t(alpha) << 48) | 0x0000333322221111ull;
                    d.data.layers[0].specific = encode_vector_paint_archive(a);
                    const auto source = encode_cel(d.data);
                    auto expected = d.data;
                    a.faces[0].value.color = (std::uint64_t(alpha) << 48) | 0x0000abcd23451234ull;
                    expected.layers[0].specific = encode_vector_paint_archive(a);
                    const auto r =
                        execute_line_color_tool(d, {0x1234, 0x2345, 0xabcd, 0x9876}, whole(), Rect{12, 12, 1, 1});
                    check(
                        r.performed && r.changed_records == 1 && r.storage_changed && r.history_recorded &&
                            r.dirty == Rect{6, 6, 20, 20} && encode_cel(d.data) == encode_cel(expected),
                        "native Face WholeVector selects Region interior and preserves alpha WORD independently of target depth");
                    check(undo(d) && encode_cel(d.data) == source && redo(d) &&
                              encode_cel(d.data) == encode_cel(expected),
                          "whole Face solid color survives CEL reopen and Undo/Redo without touching raw caches");
                    const auto same =
                        execute_line_color_tool(d, {0x1234, 0x2345, 0xabcd, 0}, whole(), Rect{12, 12, 1, 1});
                    check(same.performed && same.history_recorded && !same.storage_changed && same.changed_records == 0,
                          "same-color Face acceptance still owns history after alpha preservation");
                }
    for (unsigned kind : {2u, 4u})
        for (bool last : {false, true}) {
            auto leaf = kind == 2 ? vector_gradient_leaf() : vector_texture_leaf(64);
            if (last) {
                if (kind == 2) {
                    auto g = decode_vector_gradation(leaf);
                    g.faces = {0};
                    leaf = encode_vector_gradation(g);
                } else {
                    auto t = decode_vector_texture(leaf);
                    t.faces = {0};
                    leaf = encode_vector_texture(t);
                }
            }
            Document d(decode_cel(vector_paint_fixture(64, 0x21200000, 0, 0, kind, leaf,
                                                       kind == 2 ? vector_material_nodes() : std::vector<Bytes>{})));
            const auto source = encode_cel(d.data);
            auto expected = d.data;
            auto a = decode_vector_paint_archive(expected.layers[0]);
            a.faces[0].value.flags = 0x12340001;
            a.faces[0].value.color = 0xffffabcd23451234ull;
            a.faces[0].value.material = -1;
            if (last) {
                Writer lists;
                vector_refs(lists, {0});
                vector_refs(lists, {});
                vector_refs(lists, {});
                lists.u8(0xbe);
                expected.layers[0].planes[0].specific = lists.data;
                if (kind == 2) {
                    a.gradnodes.clear();
                    a.gradations.clear();
                    a.face_high_water[3] = 1;
                    a.face_high_water[4] = -1;
                } else {
                    a.textures.clear();
                    a.face_high_water[5] = -1;
                }
            } else if (kind == 2) {
                auto g = decode_vector_gradation(a.gradations[0].value);
                g.faces = {-17, 0};
                a.gradations[0].value = encode_vector_gradation(g);
            } else {
                auto t = decode_vector_texture(a.textures[0].value);
                t.faces = {-17, 0};
                a.textures[0].value = encode_vector_texture(t);
            }
            expected.layers[0].specific = encode_vector_paint_archive(a);
            if (!last) {
                // The native first-match detach retains a stale duplicate backlink.
                // Preserve that low-level behavior, but never publish this graph.
                auto private_layer = d.data.layers[0];
                auto private_graph = decode_vector_paint_archive(private_layer);
                vector_material_detail::PaintLists lists(private_layer.planes[0]);
                std::uint64_t nodes = 32, refs = 32, storage{}, work{};
                vector_material_detail::MaterialDetach detach{
                    private_graph, lists, private_layer, nodes, refs, storage, work, {}, {}, {}, false};
                auto& face = private_graph.faces[0].value;
                detach.detach(0, face);
                face.flags = (face.flags & 0xfffffff1u) | 1;
                face.color = 0xffffabcd23451234ull;
                if (detach.plane_changed)
                    lists.publish(private_layer.planes[0]);
                private_layer.specific = encode_vector_paint_archive(private_graph);
                check(private_layer.specific == expected.layers[0].specific &&
                          private_layer.planes[0].specific == expected.layers[0].planes[0].specific,
                      "low-level native first-match detach retains the independent stale material/backlink literal");
                d.commit(d.data, "old redo", HistorySelection::PreserveCurrent);
                d.undo();
                const auto high = d.data.layers[0].runtime_vector_high_water;
                const auto generation = d.state_generation();
                auto direct = d.data;
                const auto denied = apply_line_color_tool(direct, {0x1234, 0x2345, 0xabcd, 0}, whole());
                const auto blocked = execute_line_color_tool(d, {0x1234, 0x2345, 0xabcd, 0}, whole());
                check(
                    !denied.handled && !blocked.handled && !blocked.performed && !blocked.storage_changed &&
                        !blocked.history_recorded && encode_cel(direct) == source && encode_cel(d.data) == source &&
                        d.data.layers[0].runtime_vector_high_water == high && d.state_generation() == generation &&
                        !d.can_undo() && d.can_redo(),
                    "public consumer rejects detached stale material reverse links atomically and preserves complete source/H/generation/Redo");
                continue;
            }
            const auto r = execute_line_color_tool(d, {0x1234, 0x2345, 0xabcd, 0}, whole());
            if (!r.handled)
                std::cerr << "material kind=" << kind << " last=" << last << ": " << r.error << '\n';
            check(
                r.performed && r.history_recorded && r.storage_changed && r.changed_records == 1 &&
                    encode_cel(d.data) == encode_cel(expected),
                "Face replacement removes first material backlink, frees exclusive last-reference children and preserves retained opaque leaf bytes");
            if (last && kind == 2)
                check(d.data.layers[0].runtime_vector_high_water[9] == 1,
                      "native node H persists above an entirely released two-stop pool");
            check(undo(d) && encode_cel(d.data) == source && redo(d) && encode_cel(d.data) == encode_cel(expected),
                  "material detachment and sparse pool H changes are a single reversible transaction");
        }
    {
        Document masked(decode_cel(vector_paint_fixture(64)));
        const auto before = encode_cel(masked.data);
        BinaryMask mask(32, 24);
        mask.set(12, 12);
        const auto r = execute_line_color_tool(masked, {0x1234, 0x2345, 0xabcd, 0}, whole(), {}, &mask);
        check(r.performed && r.history_recorded && r.changed_records == 1 &&
                  decode_vector_paint_archive(masked.data.layers[0]).faces[0].value.color == 0xffffabcd23451234ull,
              "production masked Face recolor consumes the native1bit Region stencil");
        check(undo(masked) && encode_cel(masked.data) == before,
              "masked Face color candidate rolls back with complete native archive");
    }
}
DocumentData contained_face_expected(DocumentData d, bool sampled) {
    // Native no-intersection primitive literals, including copied exterior
    // Region1 allocation/release before persistent patch Region2. This oracle
    // does not call contour, mutation, pool or Region converter code.
    auto a = decode_vector_paint_archive(d.layers[0]);
    const std::vector<std::array<int, 2>> points =
        sampled ? std::vector<std::array<int, 2>>{{160, 160}, {256, 248}, {168, 256}}
                : std::vector<std::array<int, 2>>{{160, 160}, {320, 160}, {320, 320}, {160, 320}};
    const int count = int(points.size());
    for (int i = 0; i < count; ++i) {
        std::vector<int> adjacency = sampled ? std::vector<int>{i == 0 ? 4 : i + 3, i == 0 ? 6 : i + 4}
                                             : std::vector<int>{i == 0 ? 4 : i + 3, i == 0 ? 7 : i + 4};
        a.base.vertices.push_back({i + 4, {points[std::size_t(i)][0], points[std::size_t(i)][1], adjacency}, {}});
        a.border.vertices.push_back(i + 4);
    }
    const std::array<std::array<int, 2>, 3> quad_controls{{{248, 160}, {212, 252}, {164, 208}}};
    const std::array<std::array<int, 8>, 3> quad_bounds{
        {{160, 160, 257, 249, 0, 0, 0, 0}, {168, 248, 257, 257, 0, 0, 0, 0}, {160, 160, 169, 257, 0, 0, 0, 0}}};
    const std::array<std::array<int, 8>, 4> rect_bounds{{{160, 160, 321, 161, 0, 0, 0, 0},
                                                         {320, 160, 321, 321, 0, 0, 0, 0},
                                                         {160, 320, 321, 321, 0, 0, 0, 0},
                                                         {160, 160, 161, 321, 0, 0, 0, 0}}};
    for (int i = 0; i < count; ++i) {
        const int z = (i + 1) % count;
        const auto c = sampled ? quad_controls[std::size_t(i)]
                               : std::array<int, 2>{(points[std::size_t(i)][0] + points[std::size_t(z)][0]) / 2,
                                                    (points[std::size_t(i)][1] + points[std::size_t(z)][1]) / 2};
        a.base.subcurves.push_back({i + 4, {i + 4, z + 4, c[0], c[1], i + 1, {}}, {}});
        VectorModelCurve m;
        m.flags = sampled ? 2 : 3;
        m.line = -1;
        m.subcurves = {i + 4};
        m.target_kinds = {0, 1};
        m.targets = {1, 2};
        m.crosspoints = {-1, -1};
        m.scalars = sampled ? quad_bounds[std::size_t(i)] : rect_bounds[std::size_t(i)];
        a.base.models.push_back({i + 1, m, {}});
        a.border.models.push_back(i + 1);
    }
    VectorArchiveLoop hole;
    hole.region = 0;
    hole.archived_bounds = sampled ? VectorBounds{160, 160, 257, 257} : VectorBounds{160, 160, 321, 321};
    hole.members = sampled ? std::vector<VectorLineMember>{{1, 0}, {3, 0}, {2, 0}}
                           : std::vector<VectorLineMember>{{4, 0}, {3, 0}, {2, 0}, {1, 0}};
    a.loops.push_back({1, hole, {}});
    a.regions[0].value.holes = {1};
    VectorArchiveRegion region;
    region.outer.region = 2;
    region.outer.archived_bounds = hole.archived_bounds;
    for (int i = 0; i < count; ++i)
        region.outer.members.push_back({i + 1, 1});
    region.faces = {1};
    a.regions.push_back({2, region, {}});
    a.border.regions.push_back(2);
    const auto original = a.faces[0].value;
    const auto new_flags = (original.flags & 1) ? original.flags : (original.flags & 0xfffffff1u) | 1;
    const auto alpha = (original.flags & 1) ? original.color & 0xffff000000000000ull : 0xffff000000000000ull;
    a.faces.push_back({1, {2, new_flags, alpha | 0x0000abcd23451234ull, -1}, {}});
    a.base.high_water[0] = count + 3;
    a.base.high_water[2] = count + 3;
    a.base.high_water[3] = count;
    a.face_high_water[0] = 1;
    a.face_high_water[1] = 2;
    a.face_high_water[2] = 1;
    d.layers[0].specific = encode_vector_paint_archive(a);
    Writer plane;
    vector_refs(plane, {0, 1});
    vector_refs(plane, (original.flags & 15) == 2 ? std::initializer_list<int>{0} : std::initializer_list<int>{});
    vector_refs(plane, (original.flags & 15) == 4 ? std::initializer_list<int>{0} : std::initializer_list<int>{});
    plane.u8(0xbe);
    d.layers[0].planes[0].specific = plane.data;
    return d;
}
void partial_face_cases() {
    for (int depth : {32, 64})
        for (auto owner : {0x21200000u, 0x20800000u})
            for (auto alias : {0x22100001u, 0x22100002u})
                for (bool sampled : {false, true}) {
                    Document d(decode_cel(vector_paint_fixture(depth, owner)));
                    d.data.layers[0].planes[0].family = alias;
                    const auto before = encode_cel(d.data);
                    const auto expected = contained_face_expected(d.data, sampled);
                    const auto wanted = encode_cel(expected);
                    BinaryMask mask(32, 24);
                    if (sampled)
                        for (int y = 10; y < 17; ++y)
                            for (int x = 10; x < 17; ++x)
                                mask.set(x, y);
                    const auto r = execute_line_color_tool(
                        d, {0x1234, 0x2345, 0xabcd, 0x4567}, {},
                        sampled ? std::nullopt : std::optional<Rect>{Rect{10, 10, 10, 10}}, sampled ? &mask : nullptr);
                    if (!r.handled)
                        std::cerr << r.error << '\n';
                    check(
                        r.handled && r.performed && r.storage_changed && r.history_recorded && r.changed_records == 1 &&
                            r.dirty == (sampled ? Rect{8, 8, 10, 10} : Rect{8, 8, 14, 14}),
                        "partial Face publishes a native contained Region patch with direct recolor damage, independent of full context repair dirty");
                    check(
                        encode_cel(d.data) == wanted,
                        "partial Face full CEL matches independent Vertex/SC/MC/Loop/Region/Face allocation, exterior-release H, ownership and material literals");
                    check(encode_cel(decode_cel(encode_cel(d.data))) == retas_test::load_expectation::file(wanted) &&
                              undo(d) && encode_cel(d.data) == before && redo(d) && encode_cel(d.data) == wanted,
                          "partial Face graph persists through native CEL reopen and complete Undo/Redo");
                    const auto image = d.data.composite(depth);
                    const auto selected =
                        depth == 32 ? Pixel::rgba8(0x12, 0x23, 0xab) : Pixel{0x1234, 0x2345, 0xabcd, 0xffff};
                    check(
                        image.pixel(12, 13) == selected && image.pixel(9, 13) == Pixel::rgba8(255, 0, 0),
                        "real RGBA reader shows changed patch and retained source Face outside the inverse-hole boundary");
                }
    {
        Document d(decode_cel(vector_paint_fixture(64)));
        const auto before = encode_cel(d.data);
        const auto r = execute_line_color_tool(d, Pixel::rgba8(0, 255, 0), {}, Rect{7, 10, 10, 10});
        check(!r.handled && !r.performed && !r.history_recorded && !d.can_undo() && encode_cel(d.data) == before,
              "malformed inverse Loop with nullable Region refuses actual boundary repair atomically");
    }
    {
        Document d(decode_cel(vector_paint_fixture(64)));
        BinaryMask tiny(32, 24);
        tiny.set(12, 12);
        const auto before = encode_cel(d.data);
        const auto r = execute_line_color_tool(d, Pixel::rgba8(0, 255, 0), {}, {}, &tiny);
        check(r.handled && !r.performed && !r.storage_changed && !r.history_recorded && encode_cel(d.data) == before &&
                  !d.can_undo(),
              "native tiny mask terminal duplicate yields no Face conversion and no invented rectangular patch");
    }
    for (int depth : {32, 64})
        for (unsigned kind : {2u, 4u}) {
            Document d(decode_cel(vector_paint_fixture(depth, 0x21200000, 0, 0, kind,
                                                       kind == 2 ? vector_gradient_leaf() : vector_texture_leaf(depth),
                                                       kind == 2 ? vector_material_nodes() : std::vector<Bytes>{})));
            const auto before = encode_cel(d.data);
            const auto wanted = encode_cel(contained_face_expected(d.data, false));
            const auto r = execute_line_color_tool(d, {0x1234, 0x2345, 0xabcd, 0}, {}, Rect{10, 10, 10, 10});
            if (!r.handled)
                std::cerr << r.error << '\n';
            check(
                r.performed && r.history_recorded && r.changed_records == 1 && encode_cel(d.data) == wanted,
                "partial Face shares inherited gradient/texture backlink then detaches only new Face, preserving complete original material bytes and siblings");
            check(
                undo(d) && encode_cel(d.data) == before && redo(d) && encode_cel(d.data) == wanted &&
                    encode_cel(decode_cel(wanted)) == retas_test::load_expectation::file(wanted),
                "partial material detachment, Region holes and sparse pool headers survive native save and Undo/Redo");
        }
    for (unsigned alpha : {0u, 0x1234u}) {
        Document d(decode_cel(vector_paint_fixture(64)));
        auto a = decode_vector_paint_archive(d.data.layers[0]);
        a.faces[0].value.color = (std::uint64_t(alpha) << 48) | 0x0000333322221111ull;
        d.data.layers[0].specific = encode_vector_paint_archive(a);
        const auto wanted = encode_cel(contained_face_expected(d.data, false));
        const auto r = execute_line_color_tool(d, {0x1234, 0x2345, 0xabcd, 0xffff}, {}, Rect{10, 10, 10, 10});
        check(
            r.performed && r.changed_records == 1 && encode_cel(d.data) == wanted,
            "partial Face5EDA20 preserves inherited zero/fractional alpha WORD while input alpha is independent of RGB replacement");
    }
    {
        Document d(decode_cel(vector_paint_fixture(64)));
        auto a = decode_vector_paint_archive(d.data.layers[0]);
        a.regions[0].value.outer.archived_bounds = {128, 128, 200, 200};
        d.data.layers[0].specific = encode_vector_paint_archive(a);
        const auto before = encode_cel(d.data);
        const auto r = execute_line_color_tool(d, Pixel::rgba8(0, 255, 0), {}, Rect{10, 10, 10, 10});
        check(
            !r.handled && !r.performed && !r.history_recorded && !d.can_undo() && encode_cel(d.data) == before,
            "malformed nullable inverse Loop combined with stale outer bbox rejects the private repair candidate atomically");
    }
    {
        Document d(decode_cel(vector_paint_fixture(64)));
        auto a = decode_vector_paint_archive(d.data.layers[0]);
        a.base.vertices[0].value.x = INT32_MAX;
        d.data.layers[0].specific = encode_vector_paint_archive(a);
        const auto before = encode_cel(d.data);
        const auto r = execute_line_color_tool(d, Pixel::rgba8(0, 255, 0), {}, Rect{10, 10, 10, 10});
        check(
            !r.handled && !r.performed && !r.history_recorded && !d.can_undo() && encode_cel(d.data) == before,
            "partial Face validates active raw endpoint domain before constructing half-open hull bounds and rejects INT32_MAX atomically");
    }
    {
        Document d(decode_cel(vector_paint_fixture(64)));
        auto a = decode_vector_paint_archive(d.data.layers[0]);
        a.base.subcurves[0].value.control_x = INT32_MAX;
        a.base.subcurves[0].value.control_y = INT32_MAX;
        d.data.layers[0].specific = encode_vector_paint_archive(a);
        const auto wanted = encode_cel(contained_face_expected(d.data, false));
        const auto r = execute_line_color_tool(d, {0x1234, 0x2345, 0xabcd, 0}, {}, Rect{10, 10, 10, 10});
        check(
            r.performed && r.history_recorded && encode_cel(d.data) == wanted,
            "partial Face leaves inactive linear control words outside the active coordinate gate and preserves their original wire values");
    }
    for (int depth : {32, 64}) {
        Document d(decode_cel(vector_paint_fixture(depth)));
        auto original = decode_vector_paint_archive(d.data.layers[0]);
        VectorArchiveRegion exterior;
        exterior.outer.region = 1;
        exterior.holes = {0};
        original.regions.push_back({1, exterior, {}});
        original.loops[0].value.region = 1;
        original.border.regions.push_back(1);
        original.face_high_water[1] = 1;
        d.data.layers[0].specific = encode_vector_paint_archive(original);
        const auto before = encode_cel(d.data);
        const auto r = execute_line_color_tool(d, Pixel::rgba8(255, 0, 0), {}, Rect{10, 10, 10, 10});
        if (!r.handled)
            std::cerr << r.error << '\n';
        const auto after = encode_cel(d.data);
        const auto a = decode_vector_paint_archive(d.data.layers[0]);
        check(
            r.performed && r.history_recorded && r.storage_changed && !r.changed_records &&
                r.dirty == Rect{8, 8, 14, 14},
            "equal-color partial Face still owns native acceptance and direct patch damage before post-color dissolution");
        check(
            a.regions.size() == original.regions.size() && a.faces.size() == original.faces.size() &&
                a.loops.size() == original.loops.size() && a.base.models.size() == original.base.models.size() &&
                a.base.subcurves.size() == original.base.subcurves.size() &&
                a.base.vertices.size() == original.base.vertices.size() && a.regions[0].value.holes.empty() &&
                a.border.models == original.border.models && a.border.regions == original.border.regions,
            "native5C1E10 post-color materializer dissolves every temporary same-material Border span and restores the sole original Region ownership");
        const auto image = d.data.composite(depth);
        check(image.pixel(12, 13) == Pixel::rgba8(255, 0, 0) && image.pixel(9, 13) == Pixel::rgba8(255, 0, 0) &&
                  encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after),
              "same-material dissolution remains visible through actual RGBA and CEL reopen consumers");
        check(undo(d) && encode_cel(d.data) == before && redo(d) && encode_cel(d.data) == after,
              "equal-color partial Face postpass preserves complete sparse-pool state in one Undo/Redo transaction");
    }
    for (int depth : {32, 64}) {
        Document d(decode_cel(vector_paint_fixture(depth)));
        const auto primary = d.data;
        auto a = decode_vector_paint_archive(d.data.layers[0]);
        VectorArchiveFace sibling{0, 0x87640001, 0xaaaaffff22220000ull, -1};
        a.faces.push_back({1, sibling, {0xe7}});
        a.regions[0].value.faces.push_back(1);
        a.face_high_water[2] = 1;
        auto second = d.data.layers[0].planes[0];
        second.common.flags[1] = 0;
        Writer source_lists;
        vector_refs(source_lists, {1});
        vector_refs(source_lists, {});
        vector_refs(source_lists, {});
        source_lists.u8(0xe8);
        second.specific = source_lists.data;
        d.data.layers[0].planes.push_back(second);
        d.data.layers[0].specific = encode_vector_paint_archive(a);
        const auto before = encode_cel(d.data);
        auto expected = contained_face_expected(primary, false);
        auto wanted = decode_vector_paint_archive(expected.layers[0]);
        wanted.faces[1].index = 2;
        wanted.faces.insert(wanted.faces.begin() + 1, {1, sibling, {0xe7}});
        sibling.region = 2;
        wanted.faces.push_back({3, sibling, {}});
        wanted.regions[0].value.faces = {0, 1};
        wanted.regions[1].value.faces = {2, 3};
        wanted.face_high_water[2] = 3;
        expected.layers[0].specific = encode_vector_paint_archive(wanted);
        Writer first_lists;
        vector_refs(first_lists, {0, 2});
        vector_refs(first_lists, {});
        vector_refs(first_lists, {});
        first_lists.u8(0xbe);
        expected.layers[0].planes[0].specific = first_lists.data;
        Writer second_lists;
        vector_refs(second_lists, {1, 3});
        vector_refs(second_lists, {});
        vector_refs(second_lists, {});
        second_lists.u8(0xe8);
        second.specific = second_lists.data;
        expected.layers[0].planes.push_back(second);
        const auto r = execute_line_color_tool(d, {0x1234, 0x2345, 0xabcd, 0}, {}, Rect{10, 10, 10, 10});
        if (!r.handled)
            std::cerr << r.error << '\n';
        check(
            r.performed && r.history_recorded && r.changed_records == 1 && encode_cel(d.data) == encode_cel(expected),
            "partial Face inherits all Region Face planes in linked order, including a hidden sibling, and recolors only first target-plane Face");
        check(undo(d) && encode_cel(d.data) == before && redo(d) && encode_cel(d.data) == encode_cel(expected),
              "sibling material/Face inheritance publishes one complete reversible archive");
    }
    {
        Document d(decode_cel(vector_paint_fixture(64)));
        const auto before = encode_cel(d.data);
        std::stop_source stop;
        stop.request_stop();
        const auto r =
            execute_line_color_tool(d, Pixel::rgba8(0, 255, 0), {}, Rect{10, 10, 10, 10}, nullptr, stop.get_token());
        check(r.cancelled && !r.performed && !r.history_recorded && !d.can_undo() && encode_cel(d.data) == before,
              "partial Face cancellation preserves complete input before mask sampling and native copy");
    }
    {
        Document d(decode_cel(vector_paint_fixture(64)));
        auto a = decode_vector_paint_archive(d.data.layers[0]);
        const auto used = d.data.layers[0].specific.size() + d.data.layers[0].planes[0].specific.size();
        a.outer_suffix.resize(a.outer_suffix.size() + 8ull * 1024 * 1024 - used, 0xef);
        d.data.layers[0].specific = encode_vector_paint_archive(a);
        const auto before = encode_cel(d.data);
        const auto r = execute_line_color_tool(d, Pixel::rgba8(0, 255, 0), {}, Rect{10, 10, 10, 10});
        check(r.performed && r.history_recorded && undo(d) && encode_cel(d.data) == before,
              "large Region edit preserves opaque data through undo");
    }
}
DocumentData canonical_face_target(int depth = 32, std::uint32_t owner = 0x21200000, unsigned kind = 1,
                                   const Bytes& material = {}) {
    auto d = decode_cel(vector_paint_fixture(depth, owner, 0, 0, kind, material,
                                             kind == 2 ? vector_material_nodes() : std::vector<Bytes>{}));
    auto a = decode_vector_paint_archive(d.layers[0]);
    VectorArchiveRegion exterior;
    exterior.outer.region = 1;
    exterior.holes = {0};
    a.regions.push_back({1, exterior, {}});
    a.loops[0].value.region = 1;
    a.border.vertices = {0, 1, 2, 3};
    a.border.regions.push_back(1);
    a.face_high_water[1] = 1;
    d.layers[0].specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData wide_face_target(int depth, std::uint32_t owner = 0x21200000, unsigned kind = 1,
                              const Bytes& material = {}) {
    auto d = canonical_face_target(depth, owner, kind, material);
    auto a = decode_vector_paint_archive(d.layers[0]);
    const std::array<VectorFaceVertex, 4> points{{{16, 16}, {480, 16}, {480, 352}, {16, 352}}};
    for (int i = 0; i < 4; ++i) {
        auto& v = a.base.vertices[std::size_t(i)].value;
        v.x = points[std::size_t(i)].x;
        v.y = points[std::size_t(i)].y;
        auto& sc = a.base.subcurves[std::size_t(i)].value;
        sc.control_x = (points[std::size_t(i)].x + points[std::size_t((i + 1) % 4)].x) / 2;
        sc.control_y = (points[std::size_t(i)].y + points[std::size_t((i + 1) % 4)].y) / 2;
    }
    a.base.models[0].value.scalars = {16, 16, 481, 353, 0, 0, 0, 0};
    a.regions[0].value.outer.archived_bounds = {16, 16, 481, 353};
    a.loops[0].value.archived_bounds = {16, 16, 481, 353};
    d.layers[0].specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData disjoint_face_expected(DocumentData d) {
    // Two translated instances of the independently recovered32/200 sampler
    // triangle. Factory exterior is copied asRegion2 and retired; positive
    // Regions3/4 survive. Equal negative extent ordering givesLoop1 right,
    // Loop2 left, then native target attachment appends left before right.
    auto a = decode_vector_paint_archive(d.layers[0]);
    const std::array<VectorFaceVertex, 3> points{{{48, 48}, {144, 136}, {56, 144}}};
    const std::array<VectorFaceVertex, 3> controls{{{136, 48}, {100, 140}, {52, 96}}};
    const std::array<VectorBounds, 3> boxes{{{48, 48, 145, 137}, {56, 136, 145, 145}, {48, 48, 57, 145}}};
    for (int part = 0; part < 2; ++part) {
        const int dx = part * 256, vbase = 4 + part * 3, mbase = 1 + part * 3, region = 3 + part, hole = 2 - part;
        for (int i = 0; i < 3; ++i) {
            const int sid = vbase + i;
            const auto point = points[std::size_t(i)], control = controls[std::size_t(i)];
            a.base.vertices.push_back(
                {sid, {point.x + dx, point.y, {i == 0 ? vbase : vbase + i - 1, i == 0 ? vbase + 2 : vbase + i}}, {}});
            a.border.vertices.push_back(sid);
            a.base.subcurves.push_back({sid, {sid, vbase + (i + 1) % 3, control.x + dx, control.y, mbase + i, {}}, {}});
            VectorModelCurve m;
            m.flags = 2;
            m.line = -1;
            m.subcurves = {sid};
            m.target_kinds = {0, 1};
            m.targets = {hole, region};
            m.crosspoints = {-1, -1};
            const auto box = boxes[std::size_t(i)];
            m.scalars = {box.left + dx, box.top, box.right + dx, box.bottom, 0, 0, 0, 0};
            a.base.models.push_back({mbase + i, m, {}});
            a.border.models.push_back(mbase + i);
        }
        VectorArchiveRegion patch;
        patch.outer.region = region;
        patch.outer.archived_bounds = {48 + dx, 48, 145 + dx, 145};
        patch.outer.members = {{mbase, 1}, {mbase + 1, 1}, {mbase + 2, 1}};
        patch.faces = {1 + part};
        a.regions.push_back({region, patch, {}});
        a.border.regions.push_back(region);
        a.faces.push_back({1 + part, {region, a.faces[0].value.flags, 0xffff0000ffff0000ull, -1}, {}});
    }
    a.loops.push_back({1, {{{4, 0}, {6, 0}, {5, 0}}, 0, {304, 48, 401, 145}, {}}, {}});
    a.loops.push_back({2, {{{1, 0}, {3, 0}, {2, 0}}, 0, {48, 48, 145, 145}, {}}, {}});
    a.regions[0].value.holes = {2, 1};
    a.base.high_water = {9, -1, 9, 6, -1, -1};
    a.face_high_water = {2, 4, 2, 0, -1, -1};
    d.layers[0].specific = encode_vector_paint_archive(a);
    Writer plane;
    vector_refs(plane, {0, 1, 2});
    vector_refs(plane, {});
    vector_refs(plane, {});
    plane.u8(0xbe);
    d.layers[0].planes[0].specific = plane.data;
    return d;
}
void curved_partial_face_cases() {
    for (int depth : {32, 64})
        for (auto owner : {0x21200000u, 0x20800000u}) {
            Document d(canonical_face_target(depth, owner));
            const auto before = encode_cel(d.data);
            BinaryMask mask(32, 24);
            for (int y = 10; y < 20; ++y)
                for (int x = 7; x < 17; ++x)
                    mask.set(x, y);
            const auto r = execute_line_color_tool(d, Pixel::rgba8(0, 255, 0), {}, {}, &mask);
            check(r.handled && r.performed && r.storage_changed && r.history_recorded && r.dirty == Rect{6, 8, 12, 13},
                  "actual sampled quadratic stencil crossing target linear Border owns native saved color damage");
            const auto a = decode_vector_paint_archive(d.data.layers[0]);
            const auto v8 = std::ranges::find(a.base.vertices, 8, &VectorPoolRecord<VectorVertex>::index);
            const auto v9 = std::ranges::find(a.base.vertices, 9, &VectorPoolRecord<VectorVertex>::index);
            check(
                v8 != a.base.vertices.end() && v9 != a.base.vertices.end() && v8->value.x == 128 &&
                    v8->value.y == 160 && v9->value.x == 128 && v9->value.y == 210 && a.base.models.size() == 4 &&
                    a.regions.size() == 3 && a.faces.size() == 2,
                "public quadratic crossing consumes fixed native intersection points and post-color residual dissolution");
            const auto image = d.data.composite(depth);
            check(!d.data.has_unrendered_content() && image.pixel(9, 13) == Pixel::rgba8(0, 255, 0) &&
                      image.pixel(12, 16) == Pixel::rgba8(0, 255, 0) &&
                      image.pixel(20, 13) == Pixel::rgba8(255, 0, 0) && image.pixel(7, 13).a == 0,
                  "actual public Bezier crossing output renders selected intersection and old outside material");
            const auto after = encode_cel(d.data);
            check(encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after) && undo(d) &&
                      encode_cel(d.data) == before && redo(d) && encode_cel(d.data) == after,
                  "public curved crossing native CEL and UndoRedo preserve actual split graph");
        }
}
void partial_face_cross_material_cases() {
    for (int depth : {32, 64})
        for (unsigned kind : {2u, 4u}) {
            auto leaf = kind == 2 ? vector_gradient_leaf() : vector_texture_leaf(depth);
            if (kind == 2) {
                auto m = decode_vector_gradation(leaf);
                m.faces = {0};
                leaf = encode_vector_gradation(m);
            } else {
                auto m = decode_vector_texture(leaf);
                m.faces = {0};
                leaf = encode_vector_texture(m);
            }
            Document d(canonical_face_target(depth, 0x21200000, kind, leaf));
            const auto before = encode_cel(d.data);
            const auto r = execute_line_color_tool(d, {0x1234, 0x2345, 0xabcd, 0}, {}, Rect{7, 10, 10, 10});
            check(r.handled && r.performed && r.changed_records == 1 && r.history_recorded,
                  "public crossing inherits gradient/texture before direct selected-side material detach");
            const auto a = decode_vector_paint_archive(d.data.layers[0]);
            bool old_material = false, new_solid = false;
            std::vector<int> live_material_faces;
            for (const auto& face : a.faces) {
                old_material |= (face.value.flags & 15) == kind && face.value.material == 0;
                new_solid |= (face.value.flags & 15) == 1 && face.value.color == 0xffffabcd23451234ull;
                if ((face.value.flags & 15) == kind && face.value.material == 0)
                    live_material_faces.push_back(face.index);
            }
            check(kind == 2 ? !a.gradations.empty() : !a.textures.empty(),
                  "crossing retains outside material payload pool");
            const auto material_faces = kind == 2 ? decode_vector_gradation(a.gradations[0].value).faces
                                                  : decode_vector_texture(a.textures[0].value).faces;
            check(
                old_material && new_solid && material_faces == live_material_faces,
                "crossed output preserves outside material children and exact surviving Face backrefs after old/new detach");
            const auto after = encode_cel(d.data);
            check(encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after) && undo(d) &&
                      encode_cel(d.data) == before && redo(d) && encode_cel(d.data) == after,
                  "public crossing material inheritance/detach and sparse children survive complete CEL and UndoRedo");
        }
}
void partial_face_context_cases() {
    for (int depth : {32, 64})
        for (bool empty_factory : {false, true}) {
            Document d(canonical_face_target(depth));
            auto a = decode_vector_paint_archive(d.data.layers[0]);
            a.faces.clear();
            a.regions[0].value.faces.clear();
            if (empty_factory) {
                a.base = {};
                a.base.high_water.fill(-1);
                a.faces.clear();
                a.gradnodes.clear();
                a.gradations.clear();
                a.textures.clear();
                a.loops.clear();
                a.regions = {{0, {{{}, 0, {}, {}}, {}, {}}, {}}};
                a.border.vertices.clear();
                a.border.models.clear();
                a.border.regions = {0};
                a.face_high_water = {-1, 0, -1, -1, -1, -1};
            }
            Writer paint;
            vector_refs(paint, {});
            vector_refs(paint, {});
            vector_refs(paint, {});
            paint.u8(0xbe);
            d.data.layers[0].planes[0].specific = paint.data;
            d.data.layers[0].specific = encode_vector_paint_archive(a);
            const auto before = encode_cel(d.data);
            const auto r = execute_line_color_tool(d, Pixel::rgba8(0, 255, 0), {}, Rect{10, 10, 10, 10});
            check(
                r.handled && !r.performed && r.storage_changed && !r.history_recorded && !r.changed_records &&
                    r.dirty == Rect{} && !d.can_undo(),
                "native source copy without matching target Face still publishes topology/H independently of color acceptance and history");
            const auto after = encode_cel(d.data);
            a = decode_vector_paint_archive(d.data.layers[0]);
            check(
                after != before && a.faces.empty() &&
                    encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after) &&
                    !d.data.has_unrendered_content() && d.data.composite(depth).pixel(12, 13).a == 0,
                "no-targetFace packet preserves real empty material and complete native pool state through CEL and RGBA");
        }
    {
        auto data = canonical_face_target(64);
        auto& layer = data.layers[0];
        auto candidate = decode_vector_paint_archive(layer);
        std::uint64_t wire = capacity::section - 127, nodes = 14, refs = 23, storage{}, work{};
        bool rejected = false;
        try {
            (void)vector_color_detail::cut_faces(candidate, layer, 0, 0x4321abcd23451234ull,
                                                 vector_probe_detail::Scope::rectangle({160, 160, 320, 320}), wire,
                                                 nodes, refs, storage, work, {});
        } catch (const std::length_error&) {
            rejected = true;
        }
        check(rejected && wire <= capacity::section, "face cut overflowed the shared wire count");
    }
    for (unsigned alpha : {0u, 0x1234u, 0xffffu}) {
        auto data = canonical_face_target(64);
        auto& layer = data.layers[0];
        auto a = decode_vector_paint_archive(layer);
        a.faces[0].value.color = (std::uint64_t(alpha) << 48) | 0x0000333322221111ull;
        std::uint64_t wire = layer.specific.size(), nodes = 14, refs = 23, storage{}, work{};
        const auto r = vector_color_detail::cut_faces(a, layer, 0, 0x4321abcd23451234ull,
                                                      vector_probe_detail::Scope::rectangle({160, 160, 320, 320}), wire,
                                                      nodes, refs, storage, work, {});
        const auto face = std::ranges::find(a.faces, 1, &VectorPoolRecord<VectorArchiveFace>::index);
        const auto expected_alpha = alpha == 0xffff ? 0x4321 : alpha;
        check(r.performed && r.changed_records == 1 && face != a.faces.end() &&
                  face->value.color == (std::uint64_t(expected_alpha) << 48 | 0x0000abcd23451234ull),
              "direct5EDA20 preserves fractional solid alpha but writes full incoming Color64 for original alphaFFFF");
    }
    {
        Document d(canonical_face_target(64));
        d.data.layers[0].common.width = d.data.layers[0].common.height = 256;
        BinaryMask mask(256, 256);
        // Six rows of six islands exceed one 32-slot Region page.
        for (int y = 2; y < 62; y += 10)
            for (int x = 2; x < 62; x += 10)
                for (int dy = 0; dy < 7; ++dy)
                    for (int dx = 0; dx < 7; ++dx)
                        mask.set(x + dx, y + dy);
        const auto before = encode_cel(d.data);
        const auto r = execute_line_color_tool(d, Pixel::rgba8(0, 255, 0), {}, {}, &mask);
        check(!r.handled && !r.cancelled && !r.performed && !r.history_recorded && !r.storage_changed &&
                  r.error.find("cross-page") != std::string::npos && encode_cel(d.data) == before && !d.can_undo(),
              "contours spanning multiple Region pages published partial topology or failed for another reason");
    }
#if defined(__APPLE__)
    // Observe CPU time on the actual worker before requesting cancellation.
    // This proves running public work, not a particular converter phase.
    {
        Document d(canonical_face_target(64));
        d.data.layers[0].common.width = 4096;
        d.data.layers[0].common.height = 4096;
        BinaryMask mask(4096, 4096);
        for (int y = 64; y < 4032; ++y)
            for (int x = 64; x < 4032; ++x)
                mask.set(x, y);
        const auto before = encode_cel(d.data);
        d.set_region_selection(rectangle_selection({2, 3, 4, 5}, {}, {4096, 4096}));
        const auto selection = d.region_selection;
        std::stop_source stop;
        std::atomic<bool> finished{};
        LineColorToolResult result;
        std::thread worker([&] {
            result = execute_line_color_tool(d, Pixel::rgba8(0, 255, 0), {}, {}, &mask, stop.get_token());
            finished.store(true, std::memory_order_release);
        });
        const auto native = pthread_mach_thread_np(worker.native_handle());
        bool observed = false;
        while (!finished.load(std::memory_order_acquire)) {
            thread_basic_info_data_t info{};
            mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
            if (thread_info(native, THREAD_BASIC_INFO, reinterpret_cast<thread_info_t>(&info), &count) ==
                    KERN_SUCCESS &&
                info.user_time.seconds * 1000000ll + info.user_time.microseconds >= 2000) {
                observed = true;
                stop.request_stop();
                break;
            }
            std::this_thread::yield();
        }
        worker.join();
        check(
            observed && result.cancelled && !result.performed && !result.storage_changed && !result.history_recorded &&
                encode_cel(d.data) == before && !d.can_undo(),
            "observed running public Partial Face cancellation atomically discards the private candidate and history");
        bool intact = true;
        for (int y = 0; y < 4096; ++y)
            for (int x = 0; x < 4096; ++x)
                intact &= mask.test(x, y) == (x >= 64 && x < 4032 && y >= 64 && y < 4032);
        check(d.region_selection.state == selection.state && d.region_selection.bounds == selection.bounds && intact,
              "running cancellation preserves every source mask bit and current selection snapshot");
    }
#endif
}
void mask_general_face_cases() {
    for (int depth : {32, 64})
        for (auto owner : {0x21200000u, 0x20800000u})
            for (int mode : {0, 1, 2, 3}) {
                auto data = wide_face_target(depth, owner);
                Document d(data);
                BinaryMask mask(32, 24);
                if (mode == 0) {
                    for (int y = 3; y < 10; ++y)
                        for (int x = 3; x < 10; ++x)
                            mask.set(x, y);
                    for (int y = 3; y < 10; ++y)
                        for (int x = 19; x < 26; ++x)
                            mask.set(x, y);
                }
                if (mode == 1) {
                    for (int y = 2; y < 22; ++y)
                        for (int x = 3; x < 29; ++x)
                            if (!(x >= 7 && x < 24 && y >= 5 && y < 20))
                                mask.set(x, y);
                    for (int y = 10; y < 17; ++y)
                        for (int x = 13; x < 20; ++x)
                            mask.set(x, y);
                }
                if (mode == 2) {
                    for (int y = 3; y < 10; ++y)
                        for (int x = 3; x < 10; ++x)
                            mask.set(x, y);
                    for (int y = 10; y < 17; ++y)
                        for (int x = 10; x < 17; ++x)
                            mask.set(x, y);
                }
                if (mode == 3) {
                    for (int y = 3; y < 21; ++y)
                        for (int x = 7; x < 26; ++x)
                            if (std::abs(x - 16) <= std::abs(y - 12))
                                mask.set(x, y);
                }
                std::vector<bool> original_mask;
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x)
                        original_mask.push_back(mask.test(x, y));
                const auto before = encode_cel(d.data);
                d.set_region_selection(rectangle_selection({1, 1, 2, 2}, {}, {32, 24}));
                const auto selection = d.region_selection;
                const auto r = execute_line_color_tool(d, Pixel::rgba8(0, 255, 0), {}, {}, &mask);
                if (!r.handled)
                    std::cerr << "maskmode" << mode << "=" << r.error << '\n';
                check(r.handled && r.performed && r.storage_changed && r.history_recorded,
                      "actual public mask Partial Face supports separate, nested and diagonal-contact contours");
                const auto after = encode_cel(d.data);
                if (mode == 0)
                    check(
                        after == encode_cel(disjoint_face_expected(data)),
                        "public multi-contour complete CEL matches independent sampler, inverse ordering, allocation and Paint ownership literals");
                const auto image = d.data.composite(depth);
                check(!d.data.has_unrendered_content(),
                      "mask-converted public Paint graph is accepted by actual stored consumer");
                if (mode == 0)
                    check(image.pixel(5, 6) == Pixel::rgba8(0, 255, 0) &&
                              image.pixel(21, 6) == Pixel::rgba8(0, 255, 0) &&
                              image.pixel(15, 6) == Pixel::rgba8(255, 0, 0),
                          "two public mask contours recolor both cells and preserve material between them");
                if (mode == 1)
                    check(
                        image.pixel(5, 12) == Pixel::rgba8(0, 255, 0) &&
                            image.pixel(10, 12) == Pixel::rgba8(255, 0, 0) &&
                            image.pixel(15, 13) == Pixel::rgba8(0, 255, 0),
                        "nested public mask output preserves void old Face and recolors outer/island selected Regions");
                if (mode == 2)
                    check(
                        image.pixel(5, 6) == Pixel::rgba8(0, 255, 0) &&
                            image.pixel(12, 13) == Pixel::rgba8(0, 255, 0) &&
                            image.pixel(6, 13) == Pixel::rgba8(255, 0, 0),
                        "diagonal-contact public mask normalizes actual shared contour instead of rectangular smearing");
                if (mode == 3)
                    check(
                        image.pixel(16, 6) == Pixel::rgba8(0, 255, 0) &&
                            image.pixel(16, 18) == Pixel::rgba8(0, 255, 0) &&
                            image.pixel(8, 12) == Pixel::rgba8(255, 0, 0),
                        "public bow-tie mask normalizes sampled lobe/contact geometry and preserves old material outside it");
                check(encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after) && undo(d) &&
                          encode_cel(d.data) == before && redo(d) && encode_cel(d.data) == after,
                      "multi-contour public native CEL/UndoRedo preserves complete graph and material ownership");
                bool unchanged = true;
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x)
                        unchanged &= mask.test(x, y) == original_mask[std::size_t(y * 32 + x)];
                check(unchanged && d.region_selection.state == selection.state &&
                          d.region_selection.bounds == selection.bounds,
                      "Partial Face borrows immutable source mask and preserves current selection state");
            }
}
DocumentData crossing_face_expected(DocumentData d) {  // Independent native split/order oracle: source cuts5/6 and1/7,
    // target cuts3/8 then0/9, four converter trace groups. Uncolored
    // Region6 dissolves into exterior1 in the post-color materializer;
    // 5C13D5/5C1880 choosesMC0 first for its new exterior hole.
    // 59E71B clears null-LC stroke boxes after splitting.
    auto a = decode_vector_paint_archive(d.layers[0]);
    a.base.vertices[0].value.subcurves = {0, 12};
    a.base.vertices[3].value.subcurves = {2, 6};
    a.base.vertices.push_back({5, {272, 160, {5, 9}}, {}});
    a.base.vertices.push_back({6, {272, 320, {5, 4}}, {}});
    a.base.vertices.push_back({8, {128, 160, {9, 3, 12}}, {}});
    a.base.vertices.push_back({9, {128, 320, {4, 6, 3}}, {}});
    a.base.subcurves.resize(3);
    for (auto& s : a.base.subcurves)
        s.value.model = 3;
    for (auto s : std::vector<VectorPoolRecord<VectorSubcurve>>{{3, {9, 8, 128, 240, 0, {}}, {}},
                                                                {4, {6, 9, 200, 320, 1, {}}, {}},
                                                                {5, {5, 6, 272, 240, 2, {}}, {}},
                                                                {6, {3, 9, 128, 352, 3, {}}, {}},
                                                                {9, {8, 5, 200, 160, 6, {}}, {}},
                                                                {12, {8, 0, 128, 144, 9, {}}, {}}})
        a.base.subcurves.push_back(s);
    a.base.models.clear();
    auto mc = [&](int id, std::vector<int> sc, std::array<int, 2> kinds, std::array<int, 2> targets,
                  std::array<int, 4> bounds) {
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.subcurves = sc;
        m.target_kinds = kinds;
        m.targets = targets;
        m.crosspoints = {-1, -1};
        for (int j = 0; j < 4; ++j)
            m.scalars[j] = bounds[j];
        a.base.models.push_back({id, m, {}});
    };
    mc(0, {3}, {0, 1}, {0, 5}, {128, 160, 129, 321});
    mc(1, {4}, {1, 1}, {4, 5}, {128, 320, 273, 321});
    mc(2, {5}, {1, 1}, {4, 5}, {272, 160, 273, 321});
    mc(3, {0, 1, 2, 6}, {0, 1}, {0, 4}, {128, 128, 385, 385});
    mc(6, {9}, {1, 1}, {4, 5}, {128, 160, 273, 161});
    mc(9, {12}, {0, 1}, {0, 4}, {128, 128, 129, 161});
    VectorArchiveLoop boundary;
    boundary.region = 1;
    boundary.archived_bounds = {128, 128, 385, 385};
    boundary.members = {{0, 0}, {3, 0}, {9, 0}};
    a.loops = {{0, boundary, {}}};
    VectorArchiveRegion ext;
    ext.outer.region = 1;
    ext.holes = {0};
    VectorArchiveRegion red;
    red.outer.region = 4;
    red.outer.archived_bounds = {128, 128, 385, 385};
    red.outer.members = {{1, 0}, {2, 0}, {6, 0}, {9, 1}, {3, 1}};
    red.faces = {1};
    VectorArchiveRegion green;
    green.outer.region = 5;
    green.outer.archived_bounds = {128, 160, 273, 321};
    green.outer.members = {{6, 1}, {2, 1}, {1, 1}, {0, 1}};
    green.faces = {2};
    a.regions = {{1, ext, {}}, {4, red, {}}, {5, green, {}}};
    a.faces = {{1, {4, 0x12340001, 0xffff00000000ffffull, -1}, {}},
               {2, {5, 0x12340001, 0xffff0000ffff0000ull, -1}, {}}};
    a.base.high_water = {9, -1, 12, 9, -1, -1};
    a.face_high_water = {2, 6, 2, 0, -1, -1};
    a.border.vertices = {0, 1, 2, 3, 5, 6, 8, 9};
    a.border.models = {2, 6, 1, 3, 0, 9};
    a.border.regions = {1, 4, 5};
    d.layers[0].specific = encode_vector_paint_archive(a);
    Writer w;
    vector_refs(w, {1, 2});
    vector_refs(w, {});
    vector_refs(w, {});
    w.u8(0xbe);
    d.layers[0].planes[0].specific = w.data;
    return d;
}
void general_partial_face_cases() {
    for (int depth : {32, 64})
        for (auto owner : {0x21200000u, 0x20800000u}) {
            auto source = canonical_face_target(depth, owner);
            Document d(source);
            const auto before = encode_cel(source);
            const auto r = execute_line_color_tool(d, Pixel::rgba8(0, 255, 0), {}, Rect{7, 10, 10, 10});
            if (!r.handled)
                std::cerr << "canonicalcross=" << r.error << '\n';
            check(r.handled && r.performed && r.storage_changed && r.history_recorded && r.dirty == Rect{6, 8, 13, 14},
                  "actual partial Face intersects complete target Border topology instead of contained shortcut");
            const auto after = encode_cel(d.data);
            check(
                after == encode_cel(crossing_face_expected(source)),
                "complete crossing CEL matches independent original-span splits, four trace groups, material dissolution and sparse pool literals");
            const auto image = d.data.composite(depth);
            check(
                !d.data.has_unrendered_content() && image.pixel(9, 13) == Pixel::rgba8(0, 255, 0) &&
                    image.pixel(20, 13) == Pixel::rgba8(255, 0, 0) && image.pixel(7, 13).a == 0,
                "crossing rectangle recolors only selected old filled intersection and retains old material/exterior");
            check(encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after) && undo(d) &&
                      encode_cel(d.data) == before && redo(d) && encode_cel(d.data) == after,
                  "native crossed Partial Face complete CEL32/64 and Paint/Select roots undo/redo and reopen");
        }
}
void partial_cases() {
    for (int depth : {32, 64})
        for (int selector : {0, 1}) {
            Document d(decode_cel(lcol_oracle::fixture(depth, selector, false)));
            const auto before = encode_cel(d.data);
            const auto expected = encode_cel(decode_cel(lcol_oracle::fixture(depth, selector, true)));
            const auto r = execute_line_color_tool(d, {0xdef0, 0x9abc, 0x5678, 0x1234}, {}, Rect{8, 7, 8, 2});
            if (!r.handled)
                std::cerr << r.error << '\n';
            check(r.handled && r.performed && r.storage_changed && r.history_recorded && r.changed_records == 1,
                  "partial LCOL materializes actual selected topology and one color/history result");
            check(
                encode_cel(d.data) == expected,
                "complete native two-cut CEL literal matches sparse pools, owner order, profiles, CP cache timing and suffix retention");
            check(undo(d) && encode_cel(d.data) == before && redo(d) && encode_cel(d.data) == expected,
                  "partial native topology is a single complete Undo/Redo transaction");
        }
}
void partial_side_cases() {
    for (int depth : {32, 64})
        for (bool side : {false, true}) {
            const auto source = side ? lcol_oracle::sided(depth, depth == 32 ? 1 : 0, false)
                                     : decode_cel(lcol_oracle::fixture(depth, 0, false));
            const auto wanted =
                side ? lcol_oracle::sided(depth, depth == 32 ? 1 : 0, true) : lcol_oracle::one_cut_expected(source);
            Document d(source);
            const auto before = encode_cel(source);
            if (side) {
                auto native = source;
                auto& layer = native.layers[0];
                auto paint = decode_vector_paint_archive(layer);
                std::uint64_t wire = layer.specific.size(), nodes = 64, refs = 64, storage{}, work{};
                const auto cut = vector_color_detail::cut_lines(
                    paint.base, &paint, layer, 1, {0}, vector_probe_detail::Scope::rectangle({128, 112, 256, 144}),
                    wire, nodes, refs, storage, work, {});
                for (int id : cut.selected)
                    std::ranges::find(paint.base.lines, id, &VectorPoolRecord<VectorLine>::index)->value.color =
                        lcol_oracle::new_color;
                layer.specific = encode_vector_paint_archive(paint);
                check(
                    encode_cel(native) == encode_cel(wanted),
                    "low-level side0 Loop/side1 Region cut preserves the complete independent native side-list literal");
                auto direct = source;
                const auto denied =
                    apply_line_color_tool(direct, {0xdef0, 0x9abc, 0x5678, 0x1234}, {}, Rect{8, 7, 8, 2});
                const auto blocked = execute_line_color_tool(d, {0xdef0, 0x9abc, 0x5678, 0x1234}, {}, Rect{8, 7, 8, 2});
                check(
                    !denied.handled && !blocked.handled && !blocked.history_recorded && !blocked.storage_changed &&
                        !d.can_undo() && encode_cel(direct) == before && encode_cel(d.data) == before,
                    "public side-list candidate with an identity-open Face contour is rejected atomically by its actual consumer");
                continue;
            }
            const auto r = execute_line_color_tool(d, {0xdef0, 0x9abc, 0x5678, 0x1234}, {},
                                                   side ? Rect{8, 7, 8, 2} : Rect{24, 7, 9, 2});
            if (!r.handled)
                std::cerr << r.error << '\n';
            check(
                r.handled && r.performed && r.storage_changed && r.history_recorded &&
                    encode_cel(d.data) == encode_cel(wanted),
                "partial terminal-A snap and Paint side0 Loop/side1 Region replacement match complete independent CEL including saved caches");
            check(undo(d) && encode_cel(d.data) == before && redo(d) && encode_cel(d.data) == encode_cel(wanted),
                  "snap/side topology transaction restores native pool H, order and all retained bytes");
            check(encode_cel(decode_cel(encode_cel(d.data))) == retas_test::load_expectation::file(encode_cel(wanted)),
                  "split side Loop/embedded Region graph reopens with reciprocal live ownership");
        }
}
void partial_numeric_cases() {
    for (int depth : {32, 64}) {
        for (const auto& c : lcol_oracle::profiles) {
            const auto source = lcol_oracle::profile_source(depth, c),
                       wanted = lcol_oracle::profile_expected(source, c);
            Document d(source);
            const auto before = encode_cel(source);
            const auto r = execute_line_color_tool(d, {0xdef0, 0x9abc, 0x5678, 0x1234}, {}, Rect{16, 7, 17, 2});
            check(
                r.performed && r.history_recorded && encode_cel(d.data) == encode_cel(wanted),
                "native strict .001 F32 boundary and duplicate t0 width split matches independent complete CEL profile/CP/cache literals");
            check(undo(d) && encode_cel(d.data) == before && redo(d) && encode_cel(d.data) == encode_cel(wanted),
                  "duplicate/epsilon generated profile is one complete reversible topology transaction");
        }
        {
            const auto source = decode_cel(lcol_oracle::fixture(depth, 1, false));
            auto wanted = decode_cel(lcol_oracle::fixture(depth, 1, true));
            auto a = decode_vector_line_archive(wanted.layers[0]);
            for (int i = 0; i < 4; ++i)
                a.crosspoints[i].value.words = lcol_oracle::maskCP[i];
            a.models[0].value.scalars = {128, 128, 257, 129, 125, 126, 259, 130};
            a.lines[1].value.archived_bounds = {125, 126, 259, 130};
            wanted.layers[0].specific = encode_vector_line_archive(a);
            Document d(source);
            BinaryMask mask(64, 32);
            for (int y = 7; y < 9; ++y)
                for (int x = 8; x < 16; ++x)
                    mask.set(x, y);
            const auto r = execute_line_color_tool(d, {0xdef0, 0x9abc, 0x5678, 0x1234}, {}, {}, &mask);
            check(
                r.performed && r.history_recorded && encode_cel(d.data) == encode_cel(wanted),
                "native mask ten-step directed hints and retained CP rebuild match complete independent CEL with mixed mode1/3 CP words");
            check(mask.extent({0, 0, 64, 32}) == Rect{8, 7, 8, 2} && undo(d) &&
                      encode_cel(d.data) == encode_cel(source) && redo(d) && encode_cel(d.data) == encode_cel(wanted),
                  "partial cutter borrows immutable original mask and restores exact topology through Undo/Redo");
        }
        {
            Document d(lcol_oracle::quad_source(depth, 128));
            const auto before = encode_cel(d.data);
            const auto r = execute_line_color_tool(d, {0xdef0, 0x9abc, 0x5678, 0x1234}, {}, Rect{7, -50, 2, 41});
            const auto a = decode_vector_line_archive(d.data.layers[0]);
            check(
                r.performed && r.history_recorded && a.vertices.size() == 3 && a.vertices[2].value.x == 127 &&
                    a.vertices[2].value.y == -145 && a.subcurves.size() == 2 && a.subcurves[0].value.control_x == 128 &&
                    a.subcurves[0].value.control_y == -137 && a.subcurves[1].value.control_x == 128 &&
                    a.subcurves[1].value.control_y == -507,
                "sampled quadratic cut preserves negative floor and truncates delta(-1,0) correction toward zero using temporary-child closest parameters");
            const auto after = encode_cel(d.data);
            check(undo(d) && encode_cel(d.data) == before && redo(d) && encode_cel(d.data) == after &&
                      encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after),
                  "bounded negative quadratic split supports native history and exact CEL reopen");
        }
        {
            auto d = lcol_oracle::quad_source(depth);
            const auto before = encode_cel(d);
            auto layer = d.layers[0];
            auto a = decode_vector_line_archive(layer);
            std::uint64_t wire = layer.specific.size(), nodes = 32, refs = 32, storage{}, work{};
            const auto cut = vector_color_detail::cut_lines(
                a, nullptr, layer, 0, {0}, vector_probe_detail::Scope::rectangle({99999984, -800, 100000016, -192}),
                wire, nodes, refs, storage, work, {});
            check(cut.topology_changed && a.vertices[2].value.x == 100000002 && a.vertices[2].value.y == -193 &&
                      a.subcurves[0].value.control_x == 100000001 && a.subcurves[0].value.control_y == -163 &&
                      a.subcurves[1].value.control_x == 100000001 && a.subcurves[1].value.control_y == -489,
                  "low-level large quadratic cut retains the independent native nonzero delta correction literal");
            const auto r = apply_line_color_tool(d, {0xdef0, 0x9abc, 0x5678, 0x1234}, {}, Rect{6249999, -50, 2, 38});
            check(!r.handled && !r.performed && !r.storage_changed && encode_cel(d) == before,
                  "public large quadratic candidate beyond the actual fixed-point consumer rejects before publication");
        }
    }
    {
        Document d(decode_cel(lcol_oracle::fixture(32, 17, false)));
        auto wanted = decode_cel(lcol_oracle::fixture(32, 1, true));
        auto a = decode_vector_line_archive(wanted.layers[0]);
        a.lines[1].value.members[0].selector = 17;
        wanted.layers[0].specific = encode_vector_line_archive(a);
        const auto r = execute_line_color_tool(d, {0xdef0, 0x9abc, 0x5678, 0x1234}, {}, Rect{8, 7, 8, 2});
        check(r.performed && encode_cel(d.data) == encode_cel(wanted),
              "child LC split selectors normalize to1 while selected append retains the original full selector17");
    }
}
void wrapped_hint_case() {
    Document d(decode_cel(lcol_oracle::fixture(32, 1, false)));
    auto a = decode_vector_line_archive(d.data.layers[0]);
    a.vertices[0].value.x = -1;
    a.vertices[0].value.y = 0;
    a.vertices[1].value.x = -4;
    a.vertices[1].value.y = 8000;
    a.subcurves[0].value.control_x = 2;
    a.subcurves[0].value.control_y = 4000;
    a.models[0].value.flags = 0;
    a.models[0].value.scalars = {-4, 0, 3, 8001, -6, -2, 5, 8003};
    a.lines[0].value.archived_bounds = {-6, -2, 5, 8003};
    d.data.layers[0].specific = encode_vector_line_archive(a);
    const auto before = encode_cel(d.data);
    const auto r =
        execute_line_color_tool(d, {0xdef0, 0x9abc, 0x5678, 0x1234}, {}, Rect{-134217728, -1, 134217728, 502});
    if (!r.handled)
        std::cerr << r.error << '\n';
    const auto out = decode_vector_line_archive(d.data.layers[0]);
    check(
        r.performed && r.history_recorded && out.crosspoints.size() == 2 && out.crosspoints[0].value.words[0] == 3 &&
            out.crosspoints[0].value.words[1] == 1,
        "rectangle boundary distance uses native DWORD SUB/ABS(INTMIN) signed minimum, selecting Left hints at sampled exit(0,2666)");
    check(
        out.vertices.size() == 3 && out.vertices[2].value.x == 0 && out.vertices[2].value.y == 2666 &&
            out.subcurves[0].value.control_x == 0 && out.subcurves[0].value.control_y == 1333 &&
            out.subcurves[1].value.control_x == -1 && out.subcurves[1].value.control_y == 5333,
        "wrapped ROI hint fixture uses independent F32 sampled parameter3eaaae75 and original child closest/trunc controls");
    check(undo(d) && encode_cel(d.data) == before, "wrapped boundary hint topology remains atomic and reversible");
}
void loaded_profile_case() {
    for (int depth : {32, 64}) {
        Document d(decode_cel(lcol_oracle::fixture(depth, 1, false)));
        auto a = decode_vector_line_archive(d.data.layers[0]);
        a.scales[0].value.parameter_bits = 0x3e000000;
        a.scales[1].value.parameter_bits = 0x3f400000;
        d.data.layers[0].specific = encode_vector_line_archive(a);
        const auto source = encode_cel(d.data), wanted = encode_cel(decode_cel(lcol_oracle::fixture(depth, 1, true)));
        const auto r = execute_line_color_tool(d, {0xdef0, 0x9abc, 0x5678, 0x1234}, {}, Rect{8, 7, 8, 2});
        check(
            r.performed && r.history_recorded && encode_cel(d.data) == wanted,
            "5A6C70 native archive load overwrites runtime head/tail parameters0/1 before5A7FD0 cut, independently of retained source raw endpoint bits");
        check(undo(d) && encode_cel(d.data) == source,
              "loaded-profile cut Undo preserves original noncanonical wire endpoint words");
    }
}
void topology_without_color_case() {
    for (int depth : {32, 64}) {
        Document d(decode_cel(lcol_oracle::fixture(depth, 1, false)));
        auto a = decode_vector_line_archive(d.data.layers[0]);
        a.vertices[0].value = {-2, -4, {0}};
        a.vertices[1].value = {18, 16, {0, 1}};
        a.vertices.push_back({2, {40, 40, {1}}, {}});
        a.subcurves[0].value = {0, 1, 8, 6, 0, {0, 1}};
        a.subcurves.push_back({1, {1, 2, 29, 28, 0, {}}, {0xc1}});
        a.models[0].value.subcurves = {0, 1};
        a.models[0].value.flags = 3;
        a.models[0].value.scalars = {-2, -4, 41, 41, -3, -5, 42, 42};
        a.lines[0].value.archived_bounds = {-3, -5, 42, 42};
        a.high_water[0] = 2;
        a.high_water[2] = 1;
        d.data.layers[0].specific = encode_vector_line_archive(a);
        Writer top, lines, plane;
        lcol_oracle::refs(top, {0, 1, 2});
        lcol_oracle::refs(top, {0});
        top.u8(0xa1);
        lcol_oracle::refs(lines, {0});
        lines.u8(0xb2);
        plane.section(top.data);
        plane.section(lines.data);
        plane.u8(0xc3);
        d.data.layers[0].planes[0].specific = plane.data;
        const auto before = encode_cel(d.data);
        const auto r = execute_line_color_tool(d, Pixel::rgba8(255, 0, 0), {}, Rect{1, 0, 1, 1});
        check(r.handled && !r.performed && r.storage_changed && r.history_recorded && !r.changed_records &&
                  encode_cel(d.data) != before,
              "internal snap can publish native topology and history even with no selected/color-accepted LC");
        const auto out = decode_vector_line_archive(d.data.layers[0]);
        check(
            out.vertices.size() == 3 && out.subcurves.size() == 2 && out.models.size() == 2 &&
                out.models[0].index == 1 && out.models[1].index == 2 && out.high_water[3] == 2 &&
                out.high_water[4] == 1 && out.lines.size() == 1 && out.lines[0].value.color == a.lines[0].value.color &&
                out.lines[0].value.archived_bounds == a.lines[0].value.archived_bounds,
            "no-selected snap preserves original Vertex/SC/Scale identities, Line style/cache and native MC/CP pool allocation");
        check(out.models[0].value.flags == 0x23 && out.models[1].value.flags == 0x13 &&
                  out.models[0].value.scalars == std::array<int, 8>{-2, -4, 19, 17, -3, -5, 20, 18} &&
                  out.models[1].value.scalars == std::array<int, 8>{18, 16, 41, 41, 17, 15, 42, 42},
              "no-selected MC caches are computed before cut CP writes and remain unrefreshed");
        check(out.crosspoints.size() == 2 && out.crosspoints[0].value.words == lcol_oracle::noSelectedCP[0] &&
                  out.crosspoints[1].value.words == lcol_oracle::noSelectedCP[1],
              "no-selected native cut emits complete independent mixed mode1/3 CP words before residual cache refresh");
        check(out.subcurves[0].value.model == 1 && out.subcurves[1].value.model == 2 &&
                  out.subcurves[1].suffix == Bytes{0xc1} &&
                  vector_line_plane_topology(d.data.layers[0].planes[0]).models == std::vector<int>{1, 2},
              "snapped child MCs transfer existing SC suffixes and publish native topology owner order");
        const auto after = encode_cel(d.data);
        check(undo(d) && encode_cel(d.data) == before && redo(d) && encode_cel(d.data) == after,
              "topology-only no-selected edit is a complete reversible history item");
    }
}
void partial_edge_cases() {
    {
        Document d(decode_cel(lcol_oracle::fixture(32, 1, false)));
        auto a = decode_vector_line_archive(d.data.layers[0]);
        a.vertices[0].value.x = 127;
        a.vertices[1].value.x = 128;
        a.subcurves[0].value.control_x = 127;
        a.models[0].value.scalars = {127, 128, 129, 129, 125, 126, 131, 131};
        d.data.layers[0].specific = encode_vector_line_archive(a);
        const auto before = encode_cel(d.data);
        const auto r = execute_line_color_tool(d, Pixel::rgba8(255, 0, 0), {}, Rect{8, 7, 1, 2});
        check(
            r.handled && !r.performed && !r.storage_changed && r.history_recorded && r.dirty == Rect{-2, 5, 36, 5} &&
                encode_cel(d.data) == before,
            "endpoint-only Any hit with no sampled event retains native nonempty-damage history despite no selected LC/color acceptance");
        check(undo(d) && encode_cel(d.data) == before && redo(d) && encode_cel(d.data) == before,
              "native no-selected LC history is a reversible no-op candidate");
    }
    {
        Document d(decode_cel(lcol_oracle::fixture(64, 1, false)));
        const auto before = encode_cel(d.data);
        const auto r = execute_line_color_tool(d, Pixel::rgba8(255, 0, 0), {}, Rect{40, 20, 1, 1});
        check(r.handled && !r.performed && !r.storage_changed && !r.history_recorded && encode_cel(d.data) == before &&
                  !d.can_undo(),
              "partial scope miss has no native damage/history and preserves every byte");
    }
    {
        Document d(decode_cel(lcol_oracle::fixture(64, 1, false)));
        const auto before = encode_cel(d.data);
        std::stop_source stop;
        stop.request_stop();
        const auto r =
            execute_line_color_tool(d, Pixel::rgba8(255, 0, 0), {}, Rect{8, 7, 8, 2}, nullptr, stop.get_token());
        check(r.cancelled && !r.performed && !r.history_recorded && encode_cel(d.data) == before && !d.can_undo(),
              "partial cutter cancellation protects source and Undo before topology materialization");
    }
    {
        Document d(decode_cel(lcol_oracle::fixture(64, 1, false)));
        auto a = decode_vector_line_archive(d.data.layers[0]);
        a.lines[0].value.color = lcol_oracle::new_color;
        d.data.layers[0].specific = encode_vector_line_archive(a);
        const auto before = encode_cel(d.data);
        const auto r = execute_line_color_tool(d, {0xdef0, 0x9abc, 0x5678, 0}, {}, Rect{8, 7, 8, 2});
        check(
            r.performed && r.storage_changed && r.history_recorded && !r.changed_records &&
                encode_cel(d.data) != before,
            "equal-color partial edit still changes actual topology and records history independently of zero color delta");
        check(undo(d) && encode_cel(d.data) == before, "equal-color partial topology has a complete Undo");
    }
}
void consumer_admission_cases() {
    const auto reject = [&](DocumentData source, const LineColorSettings& settings, const std::optional<Rect>& roi) {
        auto direct = source;
        const auto before = encode_cel(source);
        Document doc(source);
        doc.commit(doc.data, "old redo", HistorySelection::PreserveCurrent);
        doc.undo();
        doc.set_region_selection(rectangle_selection({1, 1, 1, 1}));
        const auto generation = doc.state_generation(), selection_generation = doc.region_selection_generation();
        const auto high = doc.data.layers[0].runtime_vector_high_water;
        const auto selected = doc.region_selection;
        const auto a = apply_line_color_tool(direct, Pixel::rgba8(0, 255, 0), settings, roi);
        const auto b = execute_line_color_tool(doc, Pixel::rgba8(0, 255, 0), settings, roi);
        check(!a.handled && !a.performed && !a.storage_changed && !b.handled && !b.performed && !b.storage_changed &&
                  !b.history_recorded && !b.cancelled && encode_cel(direct) == before && encode_cel(doc.data) == before,
              "consumer failure discards both direct and execute private output and resets result fields");
        check(doc.state_generation() == generation && doc.region_selection_generation() == selection_generation &&
                  doc.region_selection == selected && doc.data.layers[0].runtime_vector_high_water == high &&
                  !doc.can_undo() && doc.can_redo(),
              "consumer rejection preserves complete live metadata, allocator H, selection generations and old Redo");
    };
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x24400000u, 0x20000200u}) {
            auto source = lcol_oracle::quad_source(depth);
            source.layers[0].family = owner;
            for (int mode : {0, 1, 2}) {
                auto settings = whole();
                settings.whole_vector = mode == 0 ? 0 : 1;
                reject(source, settings, mode == 2 ? Rect{0, 0, 1, 1} : Rect{6249999, -50, 2, 38});
            }
            source = decode_cel(vector_line_fixture(depth, owner));
            for (int mode : {0, 1}) {
                auto unsupported = source;
                if (mode == 0)
                    unsupported.layers[0].common.opacity = 50;
                else
                    unsupported.layers[0].common.opacity_mode = 5;
                reject(unsupported, whole(), {});
            }
            Document good(source);
            const auto accepted = execute_line_color_tool(good, Pixel::rgba8(0, 255, 0), whole());
            check(accepted.handled && !good.data.has_unrendered_content() &&
                      good.data.composite(depth).width == source.base.width(),
                  "ordinary32/64 success reaches the actual persistent RGBA consumer at owner depth");
        }
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u})
            for (int mode = 0; mode < 11; ++mode) {
                auto source = decode_cel(vector_paint_fixture(depth, owner));
                auto hidden = source.layers[0].planes[0];
                Writer empty;
                for (int i = 0; i < 3; ++i)
                    empty.i32(0);
                hidden.specific = empty.data;
                hidden.common.flags[1] = 0;
                if (mode == 0)
                    hidden.common.width = 1;
                if (mode == 1)
                    hidden.common.height = 1;
                if (mode == 2)
                    hidden.common.depth = 32;
                if (mode == 3)
                    hidden.common.resolution = 144;
                if (mode == 4)
                    hidden.common.x = 1;
                if (mode == 5)
                    hidden.common.position[0].value = 1;
                if (mode == 6)
                    hidden.common.opacity = 50;
                if (mode == 7)
                    hidden.common.opacity_mode = 4;
                if (mode == 8)
                    hidden.family = 0x23000001;
                if (mode == 9)
                    hidden.opaque = true;
                if (mode == 10)
                    hidden.raster = make_document(1, 1, 32).active_plane()->raster;
                source.layers[0].planes.push_back(hidden);
                reject(source, whole(), {});
            }
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u})
            for (unsigned kind : {2u, 4u}) {
                auto source = disjoint_face_expected(wide_face_target(depth, owner));
                auto& layer = source.layers[0];
                auto a = decode_vector_paint_archive(layer);
                for (int id : {1, 2}) {
                    a.faces[id].value.flags = kind;
                    a.faces[id].value.material = 0;
                }
                Bytes leaf;
                if (kind == 2) {
                    auto gradient = decode_vector_gradation(vector_gradient_leaf());
                    gradient.faces = {1, 2};
                    leaf = encode_vector_gradation(gradient);
                    a.gradations = {{0, leaf, {}}};
                    a.gradnodes.clear();
                    const auto nodes = vector_material_nodes();
                    for (int i = 0; i < 2; ++i)
                        a.gradnodes.push_back({i, nodes[i], {}});
                    a.face_high_water[3] = 1;
                    a.face_high_water[4] = 0;
                } else {
                    auto texture = decode_vector_texture(vector_texture_leaf(depth));
                    texture.faces = {1, 2};
                    leaf = encode_vector_texture(texture);
                    a.textures = {{0, leaf, {}}};
                    a.face_high_water[5] = 0;
                }
                Writer lists;
                vector_refs(lists, {0, 1, 2});
                vector_refs(lists, kind == 2 ? std::initializer_list<int>{0} : std::initializer_list<int>{});
                vector_refs(lists, kind == 4 ? std::initializer_list<int>{0} : std::initializer_list<int>{});
                lists.u8(0xbe);
                layer.planes[0].specific = lists.data;
                layer.specific = encode_vector_paint_archive(a);
                const auto before = encode_cel(source);
                auto expected = source;
                a.faces[1].value.flags = 1;
                a.faces[1].value.material = -1;
                a.faces[1].value.color = 0xffff0000ffff0000ull;
                if (kind == 2) {
                    auto gradient = decode_vector_gradation(leaf);
                    gradient.faces = {2};
                    a.gradations[0].value = encode_vector_gradation(gradient);
                } else {
                    auto texture = decode_vector_texture(leaf);
                    texture.faces = {2};
                    a.textures[0].value = encode_vector_texture(texture);
                }
                expected.layers[0].specific = encode_vector_paint_archive(a);
                Document doc(source);
                const auto result = execute_line_color_tool(doc, Pixel::rgba8(0, 255, 0), whole(), Rect{4, 4, 1, 1});
                if (!result.handled)
                    std::cerr << "shared material: " << result.error << '\n';
                check(
                    result.handled && result.performed && result.history_recorded &&
                        encode_cel(doc.data) == encode_cel(expected),
                    "valid nonlast gradient/texture detach retains the other real Face and its material, matching an independent full CEL literal");
                const auto image = doc.data.composite(depth);
                check(
                    !doc.data.has_unrendered_content() && image.pixel(4, 4) == Pixel::rgba8(0, 255, 0) &&
                        encode_cel(decode_cel(encode_cel(doc.data))) ==
                            retas_test::load_expectation::file(encode_cel(expected)),
                    "actual32/64 persistent consumer renders the selected patch while retained material and CEL bytes reopen");
                check(undo(doc) && encode_cel(doc.data) == before && redo(doc) &&
                          encode_cel(doc.data) == encode_cel(expected),
                      "consumer-admitted shared-material edit restores complete CEL and one Undo/Redo");
            }
}

void rejects() {
    Document d(decode_cel(vector_line_fixture(32, 0x22100000, 0x21220001)));
    const auto original = encode_cel(d.data);
    const auto r = execute_line_color_tool(d, Pixel::rgba8(255, 0, 0), whole());
    check(!r.handled && !r.error.empty() && !r.performed && encode_cel(d.data) == original && !d.can_undo(),
          "VertLine2122 has no safe native LCOL cast and refuses atomically");
    d = Document(decode_cel(vector_line_fixture()));
    auto initial = encode_cel(d.data);
    check(execute_line_color_tool(d, Pixel::rgba8(255, 0, 0), whole()).history_recorded,
          "create real preceding history for failure publication checks");
    const auto changed = encode_cel(d.data);
    BinaryMask bad(1, 1);
    for (int type = 0; type < 3; ++type) {
        std::stop_source stop;
        if (type == 0)
            stop.request_stop();
        const auto failure =
            execute_line_color_tool(d, Pixel::rgba8(0, 255, 0), whole(),
                                    type == 1 ? std::optional<Rect>{Rect{2147483647, 0, 1, 1}} : std::nullopt,
                                    type == 2 ? &bad : nullptr, stop.get_token());
        check((type == 0 ? failure.cancelled : !failure.handled) && !failure.performed && !failure.history_recorded &&
                  encode_cel(d.data) == changed,
              "cancellation, overflowing ROI and mismatched mask preserve full candidate and preceding history");
    }
    check(undo(d) && encode_cel(d.data) == initial, "rejected color operations do not add or destroy earlier Undo");
    {
        auto leaf = decode_vector_texture(vector_texture_leaf(64));
        leaf.faces = {-17, -18};
        Document large(decode_cel(vector_paint_fixture(64, 0x21200000, 0, 0, 4, encode_vector_texture(leaf))));
        auto a = decode_vector_paint_archive(large.data.layers[0]);
        const auto used = large.data.layers[0].specific.size() + large.data.layers[0].planes[0].specific.size();
        a.outer_suffix.resize(a.outer_suffix.size() + 8ull * 1024 * 1024 - used, 0xef);
        large.data.layers[0].specific = encode_vector_paint_archive(a);
        const auto before = encode_cel(large.data);
        const auto result = execute_line_color_tool(large, Pixel::rgba8(0, 255, 0), whole());
        check(result.performed && result.history_recorded && undo(large) && encode_cel(large.data) == before,
              "large material replacement is reversible");
    }
}
}  // namespace
int main() {
    try {
        active_busy_cases();
        line_cases();
        face_cases();
        partial_face_cases();
        general_partial_face_cases();
        curved_partial_face_cases();
        partial_face_cross_material_cases();
        partial_face_context_cases();
        mask_general_face_cases();
        partial_cases();
        partial_side_cases();
        partial_numeric_cases();
        wrapped_hint_case();
        loaded_profile_case();
        topology_without_color_case();
        partial_edge_cases();
        consumer_admission_cases();
        rejects();
        checks += lcol_currency_test::run();
        std::cout << checks << " native LCOL vector checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        lcol_currency_test::hook.armed = false;
        std::cerr << "after " << checks << " native and " << lcol_currency_test::checks
                  << " currency checks: " << e.what() << '\n';
        return 1;
    }
}
