#include "vector_native_history_fields.hpp"
#include "retas/gradation_tool.hpp"
#include "retas/fill.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/vector_color_metadata.hpp"
#include <algorithm>
#include <bit>
#include <filesystem>
#include <iostream>
#include <cstdlib>
#include <new>
#include <limits>

namespace {
using namespace retas;
unsigned owner_family = 0x21200000, child_family = 0x22100001;
int checks{};
std::size_t forbidden{}, watched{}, copies{}, stop_on_copy{};
bool observed{};
std::stop_source* allocation_stop{};
void check(bool yes, const char* reason) {
    ++checks;
    if (!yes)
        throw std::runtime_error(reason);
}
void refs(Writer& w, const std::vector<int>& v) {
    w.i32(int(v.size()));
    for (int id : v)
        w.i32(id);
}
constexpr std::uint64_t red = 0xffff00000000ffffull, blue = 0xffffffff00000000ull;
constexpr GradationAxisPacket axis{0, 0, 32, 0, 1};
GradationToolSettings settings() {
    GradationToolSettings s;
    s.stops = {{red, 0}, {blue, 1}};
    return s;
}
DocumentData fixture(int depth, bool second = false) {
    auto d = make_document(4, 4, depth);
    auto& l = d.layers[0];
    l.family = owner_family;
    l.common.flags[2] = 1;
    l.current_plane = 0;
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common = l.common;
    a.border.common.resolution *= 16;
    a.border.common.width = a.border.common.height = a.border.common.depth = 0;
    const int count = second ? 2 : 1;
    a.regions = {{0, {{{}, 0, {}, {}}, {}, {}}, {0xd1}}};
    a.border.regions = {0};
    for (int ring = 0; ring < count; ++ring) {
        const int offset = ring * 4, x = ring * 32, region = ring + 1;
        const std::array<std::array<int, 2>, 4> v{{{x, 0}, {x + 32, 0}, {x + 32, 32}, {x, 32}}};
        for (int i = 0; i < 4; ++i) {
            const int id = offset + i, next = offset + (i + 1) % 4;
            a.base.vertices.push_back({id, {v[i][0], v[i][1], {id, offset + (i + 3) % 4}}, {std::uint8_t(0xa0 + i)}});
            a.base.subcurves.push_back(
                {id, {id, next, (v[i][0] + v[(i + 1) % 4][0]) / 2, (v[i][1] + v[(i + 1) % 4][1]) / 2, id, {}}, {0xb1}});
            VectorModelCurve m;
            m.flags = 15;
            m.line = -1;
            m.subcurves = {id};
            m.target_kinds = {0, 1};
            m.targets = {ring, region};
            m.crosspoints = {-1, -1};
            m.scalars = {std::min(v[i][0], v[(i + 1) % 4][0]),
                         std::min(v[i][1], v[(i + 1) % 4][1]),
                         std::max(v[i][0], v[(i + 1) % 4][0]) + 1,
                         std::max(v[i][1], v[(i + 1) % 4][1]) + 1,
                         0,
                         0,
                         0,
                         0};
            a.base.models.push_back({id, m, {0xb2}});
            a.border.vertices.push_back(id);
            a.border.models.push_back(id);
        }
        a.regions.push_back(
            {region,
             {{{{offset, 1}, {offset + 1, 1}, {offset + 2, 1}, {offset + 3, 1}}, region, {x, 0, x + 33, 33}, {}},
              {},
              {ring}},
             {0xc1}});
        a.border.regions.push_back(region);
        a.loops.push_back(
            {ring,
             {{{offset, 0}, {offset + 3, 0}, {offset + 2, 0}, {offset + 1, 0}}, 0, {x, 0, x + 33, 33}, {}},
             {0xc2}});
        a.regions[0].value.holes.push_back(ring);
        a.faces.push_back({ring, {region, 0x12340001, red, -1}, {0xc3}});
    }
    a.base.high_water = {count * 4 - 1, -1, count * 4 - 1, count * 4 - 1, -1, -1};
    a.face_high_water = {count - 1, count, count - 1, -1, -1, -1};
    a.outer_suffix = {0xdd};
    Plane p;
    p.family = child_family;
    p.common = a.border.common;
    p.common.flags[2] = 1;
    Writer w;
    refs(w, second ? std::vector<int>{0, 1} : std::vector<int>{0});
    refs(w, {});
    refs(w, {});
    w.u8(0xee);
    p.specific = w.data;
    l.planes = {p};
    l.specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData expected(DocumentData d) {
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    std::vector<int> fs;
    for (auto& face : a.faces) {
        face.value.flags = (face.value.flags & 0xfffffff2u) | 2;
        face.value.material = 0;
        face.value.color = 0;
        fs.push_back(face.index);
    }
    // Independent typed wire field order: native parent0, node0/red@0,
    // node1/blue@1 and ordered Face backreferences. No command generates this.
    Writer n0, n1;
    for (int lane : {65535, 0, 0, 65535})
        n0.u16(lane);
    n0.u32(0);
    for (int lane : {0, 0, 65535, 65535})
        n1.u16(lane);
    n1.u32(0x3f800000);
    a.gradnodes = {{0, n0.data, {}}, {1, n1.data, {}}};
    Writer g;
    g.u32(1);
    refs(g, {0, 1});
    refs(g, fs);
    for (int n : {0, 0, 32, 0})
        g.i32(n);
    g.u32(0x3f800000);
    a.gradations = {{0, g.data, {}}};
    a.face_high_water[3] = 1;
    a.face_high_water[4] = 0;
    Writer p;
    refs(p, fs);
    refs(p, {0});
    refs(p, {});
    p.u8(0xee);
    l.planes[0].specific = p.data;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
void pixels(const DocumentData& d) {
    const auto raster = d.composite(d.layers[0].common.depth);
    const auto display = d.composite(32);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            Pixel want{}, display_want{};
            if (x < 2 && y < 2) {
                display_want = x ? Pixel::rgba8(95, 0, 159) : Pixel::rgba8(223, 0, 31);
                want = d.layers[0].common.depth == 32
                           ? display_want
                           : (x ? Pixel{24575, 0, 40959, 65535} : Pixel{57343, 0, 8191, 65535});
            }
            check(raster.pixel(x, y) == want, "complete public gradient RGBA matches independent AA2 WORD literal");
            check(d.composite_pixel(x, y) == display_want && display.pixel(x, y) == display_want,
                  "whole display RGBA and single-pixel consumer agree with independent byte literal");
        }
}
void ordinary() {
    for (int depth : {32, 64}) {
        auto d = fixture(depth);
        const auto before = encode_cel(d);
        auto provider = settings();
        provider.add = INT32_MIN;
        const auto r = apply_gradation(d, provider, axis);
        if (!r.error.empty())
            std::cerr << r.error << '\n';
        check(r.accepted && r.performed && r.storage_changed && !r.history_recorded && !r.changed_pixels,
              "actual direct vector GRAD ignores raw Add and publishes typed storage without history");
        check(encode_cel(d) == encode_cel(expected(fixture(depth))),
              "whole twelve-pool CEL matches independent parent/node/Face/membership/suffix literal");
        pixels(d);
        const auto after = encode_cel(d);
        auto reopened = decode_cel(after);
        check(encode_cel(reopened) == after, "complete CEL reopens exact full material graph");
        pixels(reopened);
        check(after != before, "material producer changes actual CEL");
        for (int add : {0, 1, 7}) {
            auto q = fixture(depth);
            provider.add = add;
            check(apply_gradation(q, provider, axis).performed && encode_cel(q) == after,
                  "vector Add is entirely dormant");
        }
        Document doc(fixture(depth));
        const auto selection = cleared_selection({}, {4, 4});
        doc.set_region_selection(selection);
        GradationToolSession s(doc, settings());
        check(s.update(axis).accepted && !doc.can_undo() && encode_cel(doc.data) == before,
              "vector axis capture leaves original graph/history unchanged");
        auto release = settings();
        release.add = 91;
        release.type = 2;
        release.dither_choice = 3;
        release.angle_lock = 1;
        const auto done = s.finish(release);
        check(done.performed && done.storage_changed && done.history_recorded && doc.can_undo() &&
                  encode_cel(doc.data) == encode_cel(retas_test::bound_fields(d)) && doc.region_selection == selection,
              "public release retains captured Type/Dither/Angle and ignores Add");
        doc.undo();
        check(retas_test::typed_equal(doc.data, decode_cel(before)) && doc.region_selection == selection &&
                  doc.can_redo(),
              "actual VecPaint snapshot Undo restores all pool bytes");
        doc.redo();
        check(retas_test::typed_equal(doc.data, retas_test::replay_vertex_discovery(decode_cel(after))) &&
                  doc.region_selection == selection,
              "actual Redo restores material graph");
        pixels(doc.data);
    }
}
void marked_and_shared() {
    for (int depth : {32, 64}) {
        auto d = fixture(depth, true);
        auto r = apply_gradation(d, settings(), axis);
        check(r.performed && encode_cel(d) == encode_cel(expected(fixture(depth, true))),
              "one native parent serves two existing Faces in forward Region order");
        auto a = decode_vector_paint_archive(d.layers[0]);
        check(a.gradations.size() == 1 &&
                  decode_vector_gradation(a.gradations[0].value).faces == std::vector<int>({0, 1}),
              "one parent owns both consumer backreferences");
        // Mark only first Face: new parent/node allocation must precede old release.
        a.faces[0].value.flags |= 0x10000;
        d.layers[0].planes[0].common.flags[3] = 1;
        d.layers[0].specific = encode_vector_paint_archive(a);
        auto s = settings();
        s.stops = {{blue, 0}, {red, 1}};
        r = apply_gradation(d, s, axis, GradationVectorOptions{0}, {});
        check(r.performed, "FaceMark branch targets native marked existing Face");
        a = decode_vector_paint_archive(d.layers[0]);
        check(a.gradations.size() == 2 && a.gradnodes.size() == 4 && a.faces[0].value.material == 1 &&
                  a.faces[1].value.material == 0 &&
                  decode_vector_gradation(a.gradations[0].value).faces == std::vector<int>{1},
              "partial replacement preserves shared old parent and exclusive nodes");
        a.faces[0].value.flags &= ~0x10000u;
        a.faces[1].value.flags |= 0x10000u;
        d.layers[0].specific = encode_vector_paint_archive(a);
        r = apply_gradation(d, s, axis, GradationVectorOptions{0}, {});
        check(r.performed, "last old consumer replacement succeeds");
        a = decode_vector_paint_archive(d.layers[0]);
        check(a.gradations.size() == 2 && a.gradnodes.size() == 4 && a.faces[1].value.material == 2 &&
                  std::ranges::none_of(a.gradations, [](const auto& x) { return x.index == 0; }),
              "last consumer deletes old parent/nodes after new IDs allocate");
        a.faces[0].value.flags |= 0x10000u;
        a.faces[1].value.flags &= ~0x10000u;
        d.layers[0].specific = encode_vector_paint_archive(a);
        r = apply_gradation(d, settings(), axis, GradationVectorOptions{0}, {});
        a = decode_vector_paint_archive(d.layers[0]);
        check(r.performed && a.faces[0].value.material == 0,
              "subsequent native allocator reuses released lowest parent identity");
        auto zero = fixture(depth);
        auto z = decode_vector_paint_archive(zero.layers[0]);
        zero.layers[0].planes[0].common.flags[3] = 1;
        for (auto& f : z.faces)
            f.value.flags &= ~0x10000u;
        zero.layers[0].specific = encode_vector_paint_archive(z);
        const auto before = encode_cel(zero);
        Document doc(zero);
        GradationToolSession no(doc, settings(), GradationVectorOptions{0});
        check(no.update(axis).accepted, "zero Face mark capture admits");
        r = no.finish();
        check(r.accepted && !r.performed && r.storage_changed && !r.history_recorded && !doc.can_undo() &&
                  doc.can_redo() == false,
              "zero targets retain history with no orphan material");
        auto orphan = decode_vector_paint_archive(doc.data.layers[0]);
        check(orphan.gradations.empty() && orphan.gradnodes.empty() && orphan.face_high_water[3] == 1 &&
                  doc.data.layers[0].runtime_vector_high_water[9] == 1,
              "zero-target forward orphan release retains native node H residue");
    }
}
DocumentData adjacent_fixture(int depth) {
    // Independent shared-edge input: two positive Regions share MC1 with
    // opposite selector lanes. Same material may dissolve it only in whole
    // GRAD's pending materializer; FaceMark's native pending array is empty.
    auto d = make_document(9, 5, depth);
    auto& l = d.layers[0];
    l.family = owner_family;
    l.common.flags[2] = 1;
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common = l.common;
    a.border.common.resolution *= 16;
    a.border.common.width = a.border.common.height = a.border.common.depth = 0;
    const std::array<std::array<int, 2>, 6> points{{{0, 0}, {64, 0}, {64, 64}, {0, 64}, {128, 0}, {128, 64}}};
    const std::array<std::array<int, 2>, 7> ends{{{0, 1}, {1, 2}, {2, 3}, {3, 0}, {1, 4}, {4, 5}, {5, 2}}};
    for (int i = 0; i < 6; ++i) {
        a.base.vertices.push_back({i, {points[i][0], points[i][1], {}}, {}});
        a.border.vertices.push_back(i);
    }
    for (int i = 0; i < 7; ++i) {
        const auto [x, y] = ends[i];
        a.base.vertices[x].value.subcurves.push_back(i);
        a.base.vertices[y].value.subcurves.push_back(i);
        a.base.subcurves.push_back({i, {x, y, 999, -999, i, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.crosspoints = {-1, -1};
        m.subcurves = {i};
        m.target_kinds = {0, 1};
        m.targets = {0, i < 4 ? 0 : 1};
        m.scalars = {std::min(points[x][0], points[y][0]),
                     std::min(points[x][1], points[y][1]),
                     std::max(points[x][0], points[y][0]) + 1,
                     std::max(points[x][1], points[y][1]) + 1,
                     0,
                     0,
                     0,
                     0};
        if (i == 1) {
            m.target_kinds = {1, 1};
            m.targets = {1, 0};
        }
        a.base.models.push_back({i, m, {}});
        a.border.models.push_back(i);
    }
    a.regions = {{0, {{{{0, 1}, {1, 1}, {2, 1}, {3, 1}}, 0, {0, 0, 65, 65}, {}}, {}, {0}}, {}},
                 {1, {{{{4, 1}, {5, 1}, {6, 1}, {1, 0}}, 1, {64, 0, 129, 65}, {}}, {}, {1}}, {}},
                 {2, {{{}, 2, {}, {}}, {0}, {}}, {}}};
    a.loops = {{0, {{{3, 0}, {2, 0}, {6, 0}, {5, 0}, {4, 0}, {0, 0}}, 2, {0, 0, 129, 65}, {}}, {}}};
    a.faces = {{0, {0, 0x10001, blue, -1}, {}}, {1, {1, 0x10001, red, -1}, {}}};
    a.border.regions = {0, 1, 2};
    a.base.high_water = {5, -1, 6, 6, -1, -1};
    a.face_high_water = {0, 2, 1, -1, -1, -1};
    l.specific = encode_vector_paint_archive(a);
    Plane p;
    p.family = child_family;
    p.common = a.border.common;
    p.common.flags[2] = 1;
    p.common.flags[3] = 1;
    Writer w;
    refs(w, {0, 1});
    refs(w, {});
    refs(w, {});
    w.u8(0xee);
    p.specific = w.data;
    l.planes = {p};
    return d;
}
void marked_pending_boundary() {
    for (int depth : {32, 64}) {
        auto marked = adjacent_fixture(depth);
        const auto original = marked;
        auto r = apply_gradation(marked, settings(), axis, GradationVectorOptions{0}, {});
        check(r.performed && r.storage_changed, "FaceMark shared boundary applies one shared gradient");
        auto a = decode_vector_paint_archive(marked.layers[0]);
        check(a.base.models.size() == 7 && a.faces.size() == 2 && encode_cel(marked) == encode_cel(expected(original)),
              "native empty marked pending preserves full shared-edge topology and exact material CEL");
        auto whole = original;
        r = apply_gradation(whole, settings(), axis);
        a = decode_vector_paint_archive(whole.layers[0]);
        check(r.performed && a.base.models.size() == 4 && a.faces.size() == 1 && a.regions.size() == 2,
              "whole visited-Region pending correctly dissolves material-equivalent shared edge");
        check(encode_cel(decode_cel(encode_cel(marked))) == encode_cel(marked),
              "marked pending path retains its complete material graph after load");
        const auto saved = encode_cel(whole);
        const auto reopened = decode_cel(saved);
        const auto loaded = decode_vector_paint_archive(reopened.layers[0]);
        std::vector<int> model_ids;
        for (const auto& model : loaded.base.models)
            model_ids.push_back(model.index);
        check(a.base.high_water[3] == 6 && whole.layers[0].runtime_vector_high_water[3] == 6 &&
                  loaded.base.high_water[3] == 5 && model_ids == std::vector<int>{0, 2, 3, 5},
              "whole pending release preserves live MC H6 while loading rebuilds H5 from surviving identities");
        auto loaded_expected = whole;
        auto expected_archive = decode_vector_paint_archive(loaded_expected.layers[0]);
        expected_archive.base.high_water[3] = 5;
        loaded_expected.layers[0].runtime_vector_high_water[3].reset();
        loaded_expected.layers[0].specific = encode_vector_paint_archive(expected_archive);
        const auto canonical = encode_cel(reopened);
        check(canonical == encode_cel(loaded_expected),
              "whole pending load changes only the independently expected MC pool header");
        check(encode_cel(reopened, SavePolicy::ExactRaw, true) == saved &&
                  encode_cel(decode_cel(canonical)) == canonical,
              "whole pending ExactRaw retains original live H and loaded canonical output is stable");
        const auto before_image = whole.composite(depth), after_image = reopened.composite(depth);
        for (int y = 0; y < 5; ++y)
            for (int x = 0; x < 9; ++x)
                check(before_image.pixel(x, y) == after_image.pixel(x, y),
                      "whole pending load preserves every materialized pixel");
    }
}
void selection() {
    for (int depth : {32, 64}) {
        auto input = fixture(depth);
        for (auto state : {SelectionLayerState::FullPlane, SelectionLayerState::Rectangle, SelectionLayerState::Mask}) {
            Document doc(input);
            RegionSelection select;
            select.state = state;
            select.bounds = {0, 0, 1, 2};
            select.carrier_size = {1, 2};
            if (state == SelectionLayerState::Mask) {
                select.bounds = {0, 0, 8, 8};
                select.carrier_size = {8, 8};
                auto mask = std::make_shared<BinaryMask>(8, 8);
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x)
                        mask->set(x, y, true);
                select.mask = mask;
            }
            doc.set_region_selection(select);
            GradationToolSession session(doc, settings());
            check(session.update(axis).accepted, "actual state1/2/3 capture uses single native selection converter");
            const auto r = session.finish();
            if (!r.performed || !r.storage_changed || !r.history_recorded)
                std::cerr << "selstate" << int(state) << " handled" << r.handled << " accepted" << r.accepted
                          << " performed" << r.performed << " storage" << r.storage_changed << " history"
                          << r.history_recorded << " dirty" << r.dirty.x << "," << r.dirty.y << "," << r.dirty.width
                          << "," << r.dirty.height << " selection=" << r.error << '\n';
            check(r.performed && r.storage_changed && r.history_recorded && doc.can_undo() &&
                      doc.region_selection == select,
                  "actual selected public vector material delivery retains selection and owns history");
            const auto after = encode_cel(doc.data);
            {
                const bool mask = state == SelectionLayerState::Mask;
                const std::array<int, 6> live_high =
                    mask ? std::array<int, 6>{7, -1, 10, 7, -1, -1} : std::array<int, 6>{7, -1, 10, 10, -1, -1};
                const std::array<int, 6> loaded_high =
                    mask ? std::array<int, 6>{7, -1, 9, 4, -1, -1} : std::array<int, 6>{6, -1, 9, 9, -1, -1};
                const auto live = decode_vector_paint_archive(doc.data.layers[0]);
                const auto reopened = decode_cel(after);
                const auto loaded = decode_vector_paint_archive(reopened.layers[0]);
                const auto ids = [](const auto& pool) {
                    std::vector<int> result;
                    for (const auto& record : pool)
                        result.push_back(record.index);
                    return result;
                };
                check(
                    live.base.high_water == live_high && loaded.base.high_water == loaded_high &&
                        ids(loaded.base.vertices) ==
                            (mask ? std::vector<int>{0, 1, 2, 3, 5, 6, 7} : std::vector<int>{0, 1, 2, 3, 5, 6}) &&
                        ids(loaded.base.subcurves) ==
                            (mask ? std::vector<int>{0, 1, 2, 3, 4, 5, 6, 9} : std::vector<int>{0, 1, 3, 4, 5, 6, 9}) &&
                        ids(loaded.base.models) ==
                            (mask ? std::vector<int>{0, 1, 2, 3, 4} : std::vector<int>{0, 1, 3, 4, 5, 6, 9}),
                    "selection transfer reload retains explicit sparse topology IDs and reconstructs only their pool H");
                auto wanted = doc.data;
                auto archive = decode_vector_paint_archive(wanted.layers[0]);
                archive.base.high_water = loaded_high;
                for (unsigned lane : {0u, 2u, 3u})
                    if (live_high[lane] != loaded_high[lane])
                        wanted.layers[0].runtime_vector_high_water[lane].reset();
                wanted.layers[0].specific = encode_vector_paint_archive(archive);
                const auto canonical = encode_cel(reopened);
                check(canonical == encode_cel(wanted) && !doc.data.has_unrendered_content(),
                      "selection transfer load changes only the independently expected topology headers");
                check(encode_cel(reopened, SavePolicy::ExactRaw, true) == after &&
                          encode_cel(decode_cel(canonical)) == canonical,
                      "selected topology ExactRaw retains live H and loaded canonical save is stable");
                const auto before_image = doc.data.composite(depth), after_image = reopened.composite(depth);
                for (int y = 0; y < 4; ++y)
                    for (int x = 0; x < 4; ++x)
                        check(before_image.pixel(x, y) == after_image.pixel(x, y),
                              "selected topology reload preserves complete pixels");
            }
            doc.undo();
            check(retas_test::typed_equal(doc.data, input), "selected graph Undo restores entire original");
            doc.redo();
            check(retas_test::typed_equal(doc.data, retas_test::replay_vertex_discovery(decode_cel(after))),
                  "selected graph Redo restores entire candidate");
            auto packet = prepare_gradation_vector_tool_selection(select, input.layers[0].common, input.base.dpi);
            check(!packet.bypass() && packet.matches_source(select) && packet.source_snapshot().state == state,
                  "GRAD state1 packet retains original witness rather than synthetic Rectangle");
        }
    }
}
Layer cache_from(DocumentData input, bool remove_faces = false, bool empty = false) {
    auto l = input.layers[0];
    l.family = 0x20800000;
    l.common.depth = 1;
    l.planes[0].family = 0x22100001;
    auto a = decode_vector_paint_archive(l);
    for (auto& f : a.faces)
        f.value.color = 0xffff000000000000ull;
    if (remove_faces || empty) {
        a.faces.clear();
        for (auto& r : a.regions)
            r.value.faces.clear();
    }
    if (empty) {
        a.base.vertices.clear();
        a.base.models.clear();
        a.base.subcurves.clear();
        a.base.high_water.fill(-1);
        a.loops.clear();
        a.regions.resize(1);
        a.regions[0].value.holes.clear();
        a.border.vertices.clear();
        a.border.models.clear();
        a.border.regions = {0};
        a.face_high_water.fill(-1);
        a.face_high_water[1] = 0;
    }
    Writer p;
    std::vector<int> fs;
    for (auto& f : a.faces)
        fs.push_back(f.index);
    refs(p, fs);
    refs(p, {});
    refs(p, {});
    l.planes[0].specific = p.data;
    l.specific = encode_vector_paint_archive(a);
    return l;
}
void cached_and_history() {
    for (int depth : {32, 64}) {
        RegionSelection source;
        source.state = SelectionLayerState::VectorIndicated;
        source.bounds = {0, 0, 1, 2};
        source.carrier_size = {4, 4};
        auto input = fixture(depth);
        auto cache = cache_from(input);
        auto packet = freeze_cached_vector_tool_selection(cache, {0, 0}, source);
        Document doc(input);
        doc.set_region_selection(source);
        bool missing{};
        try {
            GradationToolSession reject(doc, settings());
        } catch (const std::invalid_argument&) {
            missing = true;
        }
        check(missing, "state4 rejects without actual native208 frozen cache");
        GradationToolSession s(doc, settings(), packet);
        check(s.update(axis).accepted, "actual cached208 selection gesture admits");
        const auto r = s.finish();
        check(r.performed && r.storage_changed && r.history_recorded && doc.can_undo() &&
                  doc.region_selection == source,
              "state4 actual cache executes vector producer and history");
        pixels(doc.data);
        auto after = encode_cel(doc.data);
        const auto reopened = decode_cel(after);
        const auto live = decode_vector_paint_archive(doc.data.layers[0]),
                   loaded = decode_vector_paint_archive(reopened.layers[0]);
        const auto ids = [](const auto& pool) {
            std::vector<int> result;
            for (const auto& record : pool)
                result.push_back(record.index);
            return result;
        };
        check(live.base.high_water == std::array<int, 6>{7, -1, 7, 7, -1, -1} &&
                  loaded.base.high_water == std::array<int, 6>{3, -1, 3, 3, -1, -1} &&
                  ids(loaded.base.vertices) == std::vector<int>{0, 1, 2, 3} &&
                  ids(loaded.base.subcurves) == std::vector<int>{0, 1, 2, 3} &&
                  ids(loaded.base.models) == std::vector<int>{0, 1, 2, 3},
              "state4 reload reconstructs topology H from the explicit copied identities");
        auto wanted = doc.data;
        auto archive = decode_vector_paint_archive(wanted.layers[0]);
        archive.base.high_water = {3, -1, 3, 3, -1, -1};
        for (unsigned lane : {0u, 2u, 3u})
            wanted.layers[0].runtime_vector_high_water[lane].reset();
        wanted.layers[0].specific = encode_vector_paint_archive(archive);
        const auto canonical = encode_cel(reopened);
        check(canonical == encode_cel(wanted),
              "state4 load changes only the three independently expected topology headers");
        check(encode_cel(reopened, SavePolicy::ExactRaw, true) == after &&
                  encode_cel(decode_cel(canonical)) == canonical,
              "state4 ExactRaw retains live H and loaded canonical output is stable");
        pixels(reopened);
        doc.undo();
        check(retas_test::typed_equal(doc.data, input), "state4 Undo restores full input");
        doc.redo();
        check(retas_test::typed_equal(doc.data, retas_test::replay_vertex_discovery(decode_cel(after))),
              "state4 Redo restores complete output");
        // A nonNULL actual cache with geometry but no Paint0 Face has no selected
        // Region entries. The converter still owns positive damage/history.
        auto no_faces = cache_from(input, true);
        auto converter_packet = freeze_cached_vector_tool_selection(no_faces, {0, 0}, source);
        Document converter(input);
        converter.set_region_selection(source);
        GradationToolSession cs(converter, settings(), converter_packet);
        check(cs.update(axis).accepted, "actual empty-selected cache converter draft admits");
        auto cr = cs.finish();
        check(!cr.performed && cr.storage_changed && cr.history_recorded && converter.can_undo(),
              "zero material targets preserve independent positive converter history");
        auto ca = decode_vector_paint_archive(converter.data.layers[0]);
        check(ca.gradations.empty() && ca.gradnodes.empty(), "converter-only history allocates no orphan gradient");
        converter.undo();
        check(retas_test::typed_equal(converter.data, input), "converter-only Undo restores complete pool storage");
        // Empty actual cache stays available; lowest-free allocation/release can
        // publish live allocator state while damage remains empty.
        auto empty = cache_from(input, true, true);
        auto ep = freeze_cached_vector_tool_selection(empty, {0, 0}, source);
        Document storage(input);
        storage.set_region_selection(source);
        storage.transact(
            "earlier", [](DocumentData& d) { d.layers[0].common.color = 123; }, HistorySelection::PreserveCurrent);
        storage.undo();
        check(storage.can_redo(), "storage-only probe has an existing Redo branch");
        GradationToolSession es(storage, settings(), ep);
        check(es.update(axis).accepted, "nonnull empty actual cached208 draft admits");
        const auto before = encode_cel(storage.data);
        auto er = es.finish();
        check(!er.performed && !er.history_recorded && !storage.can_undo() && storage.can_redo() &&
                  encode_cel(storage.data) == before,
              "empty cache never invents material/history and retains existing Redo");
        check(er.storage_changed &&
                  storage.data.layers[0].runtime_vector_high_water != input.layers[0].runtime_vector_high_water,
              "zero-damage allocator storage publishes through private prepared path");
        storage.redo();
        check(storage.data.layers[0].common.color == 123,
              "retained Redo remains executable after storage-only publication");
    }
}
void texture_cleanup() {
    for (int depth : {32, 64}) {
        auto d = fixture(depth);
        auto a = decode_vector_paint_archive(d.layers[0]);
        auto t = decode_vector_texture(retas_test::vector_texture_leaf(depth));
        t.faces = {0};
        a.textures = {{0, encode_vector_texture(t), {0xaa}}};
        a.face_high_water[5] = 0;
        a.faces[0].value.flags = 0x12340004;
        a.faces[0].value.material = 0;
        a.faces[0].value.color = 0;
        Writer p;
        refs(p, {0});
        refs(p, {});
        refs(p, {0});
        p.u8(0xee);
        d.layers[0].planes[0].specific = p.data;
        d.layers[0].specific = encode_vector_paint_archive(a);
        const auto r = apply_gradation(d, settings(), axis);
        check(r.performed && r.storage_changed,
              "actual public GRAD replaces embedded Texture material without sampling old image");
        a = decode_vector_paint_archive(d.layers[0]);
        check(a.textures.empty() && a.gradations.size() == 1 && a.gradnodes.size() == 2 &&
                  a.faces[0].value.flags == 0x12340002,
              "last Texture consumer cleans parent/list and preserves nonmaterial flags");
        pixels(d);
    }
}
void save_file() {
    auto input = fixture(64);
    Document doc(input);
    GradationToolSession s(doc, settings());
    check(s.update(axis).accepted && s.finish().history_recorded, "save probe delivers actual public history");
    const auto path = std::filesystem::temp_directory_path() / "retas-vector-gradation-command-contract.cel";
    doc.save(path, SavePolicy::LegacyCanonical);
    auto reopened = decode_cel(read_file(path));
    std::filesystem::remove(path);
    pixels(reopened);
    check(!reopened.has_unrendered_content(), "real CEL save/load preserves active vector gradient consumer");
}
void publication_boundaries() {
    auto original = fixture(64);
    Document history(original);
    history.data.trailing = Bytes(512 * 1024, 0x81);
    history.transact(
        "prior", [&](DocumentData& d) { d.trailing = original.trailing; }, HistorySelection::PreserveCurrent);
    GradationToolSession hs(history, settings());
    check(hs.update(axis).accepted, "existing large Undo metadata permits current-content draft");
    forbidden = 512 * 1024;
    observed = false;
    const auto result = hs.finish();
    forbidden = 0;
    check(result.performed && result.history_recorded && !observed && history.can_undo(),
          "vector finish does not copy retained old Undo metadata outside operation budget");
    history.undo();
    check(retas_test::typed_equal(history.data, original), "new history Undo restores current-content snapshot");
    history.undo();
    check(history.data.trailing.size() == 512 * 1024, "older Undo metadata remains intact without being cloned");
    Document cancelled(original);
    GradationToolSession pending(cancelled, settings());
    check(pending.update(axis).accepted, "late publication cancellation draft admits");
    std::stop_source stop;
    watched = cancelled.data.layers[0].specific.size();
    copies = 0;
    stop_on_copy = 3;
    allocation_stop = &stop;
    const auto r = pending.finish(stop.get_token());
    watched = stop_on_copy = 0;
    allocation_stop = nullptr;
    check(stop.stop_requested() && r.cancelled && !r.storage_changed && !r.history_recorded && !cancelled.can_undo() &&
              encode_cel(cancelled.data) == encode_cel(original),
          "cancellation during final rollback snapshot leaves prepared material/history unpublished");
}
void borrowed_provider_admission() {
    for (int invalid = 1; invalid < 3; ++invalid)
        for (int mode = 0; mode < 4; ++mode) {
            auto input = mode == 3 ? make_document(4, 4, 64) : fixture(64);
            if (mode == 3) {
                input.layers[0].common.flags[2] = 1;
                input.active_plane()->common.flags[2] = 1;
            } else {
                input.layers[0].runtime_vector_high_water[9] = 42;
                input.layers[0].runtime_vector_high_water[10] = 17;
            }
            Document doc(input);
            doc.transact("earlier", [](DocumentData& d) { d.trailing = {0x81}; }, HistorySelection::PreserveCurrent);
            doc.undo();
            auto provider = settings();
            provider.stops.assign(512, {red, 0});
            if (invalid == 1)
                provider.stops.back().position = std::numeric_limits<float>::quiet_NaN();
            if (invalid == 2)
                provider.stops.back().position = -1;
            if (mode != 3)
                provider.add = INT32_MIN;
            const auto before = encode_cel(doc.data);
            const auto high = doc.data.layers[0].runtime_vector_high_water;
            const auto generation = doc.state_generation();
            const auto selection = doc.region_selection;
            const auto* original_stops = provider.stops.data();
            std::optional<GradationToolSession> session;
            if (mode >= 2) {
                session.emplace(doc, settings());
                check(session->update(axis).accepted, "borrowed provider rejection draft admits");
            }
            observed = false;
            forbidden = provider.stops.size() * sizeof(GradationStop);
            const auto result = mode >= 2   ? session->finish(provider)
                                : mode == 1 ? apply_gradation(doc.data, provider, axis, GradationVectorOptions{}, {})
                                            : apply_gradation(doc.data, provider, axis);
            forbidden = 0;
            check(!observed && !result.error.empty(),
                  "count/finite/order admission rejects borrowed Stops before a matching owning-vector allocation");
            check(!result.accepted && !result.performed && !result.storage_changed && !result.history_recorded &&
                      !result.cancelled && !result.stale,
                  "invalid live provider never reports material or history publication");
            check(encode_cel(doc.data) == before && doc.data.layers[0].runtime_vector_high_water == high &&
                      doc.state_generation() == generation && doc.region_selection == selection && !doc.can_undo() &&
                      doc.can_redo(),
                  "borrowed provider failure preserves fullCEL/liveH/selection/generation and previous Redo");
            check(provider.stops.data() == original_stops && provider.stops.size() == 512,
                  "borrowed admission never consumes or mutates caller metadata");
        }
}
void rejection() {
    for (int depth : {32, 64}) {
        for (int mode = 0; mode < 8; ++mode) {
            Document doc(fixture(depth));
            GradationToolSession s(doc, settings());
            check(s.update(axis).accepted, "rejection draft admits");
            std::stop_source stop;
            if (mode == 0)
                stop.request_stop();
            if (mode == 1)
                doc.data.layers[0].specific.push_back(9);
            if (mode == 2)
                doc.data.layers[0].runtime_vector_high_water[10] = 7;
            if (mode == 3)
                doc.data.layers[0].planes[0].specific.push_back(9);
            if (mode == 4)
                doc.set_region_selection(rectangle_selection({0, 0, 1, 1}));
            if (mode == 5)
                doc.data.layers[0].common.position[1].value = -0.0;
            auto provider = settings();
            if (mode == 6)
                provider.stops = {{red, 1}, {blue, 0}};
            if (mode == 7)
                provider.stops.resize(5000);
            const auto before = encode_cel(doc.data);
            const auto r = s.finish(provider, stop.get_token());
            check(!r.performed && !r.storage_changed && !r.history_recorded && !doc.can_undo() &&
                      encode_cel(doc.data) == before && (r.cancelled || r.stale || !r.error.empty()),
                  "cancel/stale/raw owner/allocator/selection/provider budgets reject atomically");
        }
        for (int owner_mark : {0, 1})
            for (int child_mark : {0, 1}) {
                auto source = fixture(depth);
                source.layers[0].common.flags[2] = owner_mark;
                source.layers[0].planes[0].common.flags[2] = child_mark;
                auto wanted = expected(source);
                auto direct = source;
                check(
                    can_apply_gradation(source) && apply_gradation(direct, settings(), axis).performed &&
                        encode_cel(direct) == encode_cel(wanted),
                    "native query and direct producer ignore both owner/child marked lanes while preserving their bytes");
                Document doc(source);
                GradationToolSession draft(doc, settings());
                check(draft.update(axis).accepted && draft.finish().history_recorded &&
                          encode_cel(doc.data) == encode_cel(retas_test::bound_fields(wanted)),
                      "unmarked Paint/Select session produces the same independent full gradient CEL and history");
                doc.undo();
                check(retas_test::typed_equal(doc.data, source),
                      "unmarked target Undo restores full source and both mark lanes");
            }
        for (int gate = 0; gate < 6; ++gate) {
            auto bad = fixture(depth);
            if (gate == 0)
                bad.layers[0].common.flags[0] = 1;
            if (gate == 1)
                bad.layers[0].planes[0].common.flags[0] = 1;
            if (gate == 2)
                bad.layers[0].common.flags[1] = 0;
            if (gate == 3)
                bad.layers[0].planes[0].common.flags[1] = 0;
            if (gate == 4)
                bad.layers[0].family = 0x22100000;
            if (gate == 5)
                bad.layers[0].planes[0].family = 0x21110001;
            check(!can_apply_gradation(bad) && !apply_gradation(bad, settings(), axis).accepted,
                  "unsupported busy/hidden/family targets still reject before vector publication");
        }
    }
}
}  // namespace
void* operator new(std::size_t n) {
    if (forbidden && n == forbidden) {
        observed = true;
        throw std::bad_alloc();
    }
    if (watched && n == watched) {
        ++copies;
        if (allocation_stop && copies == stop_on_copy)
            allocation_stop->request_stop();
    }
    if (auto p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
    return ::operator new(n);
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
int main() {
    try {
        for (unsigned family : {0x21200000u, 0x20800000u})
            for (unsigned child : {0x22100001u, 0x22100002u}) {
                owner_family = family;
                child_family = child;
                ordinary();
                marked_and_shared();
                marked_pending_boundary();
                selection();
                cached_and_history();
                texture_cleanup();
                save_file();
                publication_boundaries();
                borrowed_provider_admission();
                rejection();
            }
        std::cout << "vector gradation tool contracts: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "vector gradation tool contracts failed after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
