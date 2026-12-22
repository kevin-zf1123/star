#include "vector_native_history_fields.hpp"
#include "retas/line_curve_tool.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/fill.hpp"
#include "../src/vector/vector_tool_output_admission.hpp"
#include <algorithm>
#include <bit>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <limits>
#include <unistd.h>
namespace {
using namespace retas;
int checks{};
std::size_t forbidden{}, watched{}, copies{}, stop_copy{};
std::stop_source* allocation_stop{};
DocumentData linecurve_history_expected(DocumentData d) {
    d = retas_test::replay_vertex_discovery(std::move(d));
    for (auto& l : d.layers)
        if (l.family == 0x22100000u || l.family == 0x24400000u) {
            const auto a = decode_vector_line_archive(l);
            for (auto& plane : l.planes) {
                vector_graph_detail::OwnerLists links(plane, nullptr);
                std::vector<int> vertices;
                const auto add = [&](int id) {
                    if (std::ranges::find(vertices, id) == vertices.end())
                        vertices.push_back(id);
                };
                // Partial VecDraw walks LC/member/SC order. This expected list is
                // independent of source slot allocation and keeps all other fields.
                for (int lid : links.lines) {
                    const auto& line = vector_graph_detail::record(const_cast<VectorLineArchive&>(a).lines, lid).value;
                    for (auto member : line.members) {
                        const auto& model =
                            vector_graph_detail::record(const_cast<VectorLineArchive&>(a).models, member.model).value;
                        for (int sid : model.subcurves) {
                            const auto& sc =
                                vector_graph_detail::record(const_cast<VectorLineArchive&>(a).subcurves, sid).value;
                            add(sc.vertex_a);
                            add(sc.vertex_b);
                        }
                    }
                }
                for (int id : links.vertices)
                    add(id);
                links.vertices = std::move(vertices);
                links.publish(plane, nullptr);
            }
        }
    return d;
}
void check(bool b, const char* m) {
    ++checks;
    if (!b)
        throw std::runtime_error(m);
}
void refs(Writer& w, std::vector<int> values) {
    w.i32(int(values.size()));
    for (int i : values)
        w.i32(i);
}
constexpr std::uint64_t pigment = 0x7807560534031201ull;
DocumentData blank(int depth, unsigned owner = 0x22100000, unsigned plane = 0x21210001) {
    auto d = make_document(32, 24, depth);
    auto& l = d.layers[0];
    l.family = owner;
    l.common.flags[2] = 0;
    l.common.x = 5;
    l.common.y = -3;
    l.current_plane = 0;
    Plane p;
    p.family = plane;
    p.common = l.common;
    p.common.flags[2] = 0;
    p.common.width = p.common.height = p.common.depth = 0;
    p.common.resolution *= 16;
    p.common.x = 999;
    VectorLineArchive a;
    a.high_water.fill(-1);
    a.header_suffix = {0xa1};
    a.body_suffix = {0xa2};
    a.layer_suffix = {0xa3};
    if (owner == 0x22100000 || owner == 0x24400000) {
        Writer t, lc, w;
        refs(t, {});
        refs(t, {});
        t.u8(0xb1);
        refs(lc, {});
        lc.u8(0xb2);
        w.section(t.data);
        w.section(lc.data);
        w.u8(0xb3);
        p.specific = w.data;
        l.planes = {p};
        l.specific = encode_vector_line_archive(a);
    } else {
        a.layer_suffix.clear();
        p.common.x = p.common.y = 0;
        Writer w;
        refs(w, {});
        w.u8(0xb3);
        p.specific = w.data;
        l.planes = {p};
        VectorPaintArchive f;
        f.base = a;
        f.face_high_water.fill(-1);
        f.border.common = p.common;
        f.border.topology_suffix = {0xc1};
        f.border.specific_suffix = {0xc2};
        f.border.record_suffix = {0xc3};
        f.outer_suffix = {0xc4};
        f.regions = {{0, {{{}, 0, {}, {}}, {}, {}}, {0xc5}}};
        f.border.regions = {0};
        f.face_high_water[1] = 0;
        l.specific = encode_vector_paint_archive(f);
    }
    return d;
}
LineCurveRawDraft draft(int variant) {
    return {variant == 0 || variant == 2 ? VectorLineCurveKind::Line : VectorLineCurveKind::Quadratic,
            {128, 128},
            variant == 3 ? LineCurveRawPoint{192, 128} : LineCurveRawPoint{128, 256},
            variant == 0 || variant == 2 || variant == 3 ? LineCurveRawPoint{256, 128} : LineCurveRawPoint{256, 256}};
}
LineToolSettings settings(int variant) {
    LineToolSettings s;
    s.pen_width_px = 2;
    if (variant >= 2) {
        s.in_on = -1;
        s.out_on = 2;
        s.in_length_px = s.out_length_px = 4;
    }
    return s;
}
std::vector<VectorPoolRecord<VectorLineScale>> sine() {
    // Independent native G128/LiLo64 quarter-sine PC53/F32 bits.
    const std::array<std::array<unsigned, 2>, 7> v{{{0, 0},
                                                    {0x3e2aaaab, 0x3f000000},
                                                    {0x3eaaaaab, 0x3f5db3d8},
                                                    {0x3f000000, 0x3f800000},
                                                    {0x3f2aaaab, 0x3f5db3d8},
                                                    {0x3f555556, 0x3f000000},
                                                    {0x3f800000, 0}}};
    std::vector<VectorPoolRecord<VectorLineScale>> out;
    for (int i = 0; i < 7; ++i)
        out.push_back({i, {v[i][1], v[i][0]}, {}});
    return out;
}
DocumentData expected(DocumentData d, int variant, std::uint64_t color) {
    auto& l = d.layers[0];
    const bool pure = (l.planes[0].family & 0x00f00000u) == 0x00100000u;
    auto paint = pure ? decode_vector_paint_archive(l) : VectorPaintArchive{};
    auto a = pure ? paint.base : decode_vector_line_archive(l);
    VectorModelCurve m;
    m.line = 0;
    m.targets = {-1, -1};
    m.crosspoints = {-1, -1};
    if (variant == 1 || variant == 4) {
        // Native545AA0 allocates original endpoint0/1, then half-splitV2,
        // leftV3,rightV4. SC allocation/release gives member chain0,3,1,4.
        if (pure) {
            a.vertices = {{0, {128, 128, {0}}, {}},
                          {1, {136, 184, {0, 1}}, {}},
                          {2, {160, 224, {1, 2}}, {}},
                          {3, {200, 248, {2, 3}}, {}},
                          {4, {256, 256, {3}}, {}}};
            a.subcurves = {{0, {0, 1, 128, 160, 0, {}}, {}},
                           {1, {1, 2, 144, 208, 0, {}}, {}},
                           {2, {2, 3, 176, 240, 0, {}}, {}},
                           {3, {3, 4, 224, 256, 0, {}}, {}}};
            m.subcurves = {0, 1, 2, 3};
        } else {
            a.vertices = {{0, {128, 128, {0}}, {}},
                          {1, {256, 256, {4}}, {}},
                          {2, {160, 224, {3, 1}}, {}},
                          {3, {136, 184, {0, 3}}, {}},
                          {4, {200, 248, {1, 4}}, {}}};
            a.subcurves = {{0, {0, 3, 128, 160, 0, {}}, {}},
                           {1, {2, 4, 176, 240, 0, {}}, {}},
                           {3, {3, 2, 144, 208, 0, {}}, {}},
                           {4, {4, 1, 224, 256, 0, {}}, {}}};
            m.subcurves = {0, 3, 1, 4};
        }
        m.flags = variant == 4 ? 0 : 2;
        m.scalars = {128, 128, 257, 257, 112, 112, 273, 273};
        a.high_water = {4, -1, pure ? 3 : 4, 0, -1, 0};
        if (variant == 4) {
            // Independent four-quarter-chord length and three ordered.5 knot
            // splits, with native lowest-free cursors. See handoff numeric oracle.
            const std::array<std::array<unsigned, 2>, 14> bits{{{0, 0},
                                                                {0x3ed3a57d, 0x3f000000},
                                                                {0x3f53a57d, 0x3f5db3d8},
                                                                {0x3f800000, 0x3f6c13dc},
                                                                {0, 0x3f6c13dc},
                                                                {0x3e75e0f0, 0x3f800000},
                                                                {0x3f800000, 0x3f800000},
                                                                {0, 0x3f800000},
                                                                {0x3f4287c4, 0x3f800000},
                                                                {0x3f800000, 0x3f6c13dc},
                                                                {0, 0x3f6c13dc},
                                                                {0x3e316a10, 0x3f5db3d8},
                                                                {0x3f162d44, 0x3f000000},
                                                                {0x3f800000, 0}}};
            for (int i = 0; i < 14; ++i)
                a.scales.push_back({!pure && i == 13 ? 18 : i, {bits[i][1], bits[i][0]}, {}});
            if (pure) {
                a.subcurves[0].value.scales = {0, 1, 2, 3};
                a.subcurves[1].value.scales = {4, 5, 6};
                a.subcurves[2].value.scales = {7, 8, 9};
                a.subcurves[3].value.scales = {10, 11, 12, 13};
            } else {
                a.subcurves[0].value.scales = {0, 1, 2, 3};
                a.subcurves[1].value.scales = {7, 8, 9};
                a.subcurves[2].value.scales = {4, 5, 6};
                a.subcurves[3].value.scales = {10, 11, 12, 18};
            }
            a.high_water[1] = pure ? 13 : 18;
        }
    } else {
        a.vertices = {{0, {128, 128, {0}}, {}}, {1, {256, 128, {0}}, {}}};
        a.subcurves = {{0, {0, 1, 192, 128, 0, {}}, {}}};
        m.subcurves = {0};
        m.flags = variant == 0 ? 3 : variant == 2 ? 1 : 0;
        m.scalars = {128, 128, 257, 129, 112, 112, 273, 145};
        a.high_water = {1, -1, 0, 0, -1, 0};
        if (variant >= 2) {
            a.scales = sine();
            a.subcurves[0].value.scales = {0, 1, 2, 3, 4, 5, 6};
            a.high_water[1] = 6;
        }
    }
    VectorLine lc;
    lc.members = {{0, 1}};
    lc.half_width_bits = 0x41800000;
    lc.color = color;
    lc.archived_bounds = {112, 112, 273, variant == 1 || variant == 4 ? 273 : 145};
    a.lines = {{0, lc, {}}};
    a.models = {{0, m, {}}};
    if (pure) {
        // A zero-area open contour walks both directed MC sides into one
        // secondary Loop. Fresh exterior merges into existingRegion0.
        a.models[0].value.target_kinds = {0, 0};
        a.models[0].value.targets = {0, 0};
        paint.base = a;
        paint.border.vertices = {};
        for (const auto& v : a.vertices)
            paint.border.vertices.push_back(v.index);
        paint.border.models = {0};
        paint.regions[0].value.holes = {0};
        paint.loops = {{0, {{{0, 1}, {0, 0}}, 0, {128, 128, 257, variant == 1 || variant == 4 ? 257 : 129}, {}}, {}}};
        paint.face_high_water[0] = 0;
        Writer w;
        refs(w, {0});
        w.u8(0xb3);
        l.planes[0].specific = w.data;
        l.specific = encode_vector_paint_archive(paint);
    } else {
        Writer top, line, w;
        std::vector<int> v;
        for (const auto& r : a.vertices)
            v.push_back(r.index);
        refs(top, v);
        refs(top, {0});
        top.u8(0xb1);
        refs(line, {0});
        line.u8(0xb2);
        w.section(top.data);
        w.section(line.data);
        w.u8(0xb3);
        l.planes[0].specific = w.data;
        l.specific = encode_vector_line_archive(a);
    }
    return d;
}
LineCurveToolResult draw(LineCurveToolSession& s, const LineCurveRawDraft& draft) {
    check(s.begin_raw(draft.start).accepted, "public vector raw start captures transient gesture");
    const auto end = s.release_endpoint_raw(draft.end);
    if (draft.kind == VectorLineCurveKind::Line)
        return end;
    check(end.accepted && !end.performed && s.stage() == LineCurveToolStage::Control,
          "public vector CURV genuinely enters second stage");
    return s.commit_control_raw(draft.control);
}
void matrix() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x24400000u, 0x21200000u, 0x20800000u})
            for (bool alias : {false, true})
                for (int variant = 0; variant < 5; ++variant) {
                    const bool pure = owner == 0x21200000 || owner == 0x20800000;
                    const unsigned plane = pure ? (alias ? 0x21120001 : 0x21110001) : (alias ? 0x21220001 : 0x21210001);
                    auto input = blank(depth, owner, plane);
                    Document d(input);
                    const auto selected = full_selection(32, 24, {77, -2}, {32, 24});
                    d.set_region_selection(selected);
                    const auto before = encode_cel(d.data);
                    LineCurveToolSession session(d, draft(variant).kind, settings(variant), pigment, false);
                    check(encode_cel(d.data) == before && !d.can_undo(),
                          "session capture never materializes output graph");
                    auto r = draw(session, draft(variant));
                    if (!r.handled)
                        std::cerr << r.error << '\n';
                    const auto color = pure ? pigment | 0xffff000000000000ull : pigment;
                    const auto wanted = encode_cel(expected(input, variant, color));
                    const Rect dirty = pure ? Rect{7, 7, 11, variant == 1 || variant == 4 ? 11 : 3}
                                            : Rect{6, 6, 13, variant == 1 || variant == 4 ? 13 : 5};
                    check(r.handled && r.performed && !r.cancelled && !r.changed_pixels && r.dirty == dirty &&
                              r.document_damage == Rect{dirty.x + 5, dirty.y - 3, dirty.width, dirty.height},
                          "real vector graph publication has native direct/temp damage channels");
                    if (encode_cel(d.data) != wanted)
                        std::cerr << "CEL mismatch " << owner << ' ' << plane << ' ' << variant << '\n';
                    check(
                        encode_cel(d.data) == wanted,
                        "entire independent native CEL includes all pools, sparse H, ordered SCs, source material, owner lists and opaque tails");
                    if (!(d.can_undo() && session.finished() && d.region_selection == selected &&
                          !d.data.has_unrendered_content()))
                        std::cerr << "state " << d.can_undo() << ' ' << session.finished() << ' '
                                  << (d.region_selection == selected) << ' ' << d.data.has_unrendered_content() << '\n';
                    check(d.can_undo() && session.finished() && d.region_selection == selected &&
                              !d.data.has_unrendered_content(),
                          "real vector owner reaches actual stored consumer and records exactly one history");
                    const auto image = d.data.composite(depth);
                    const auto sample =
                        variant == 1 || variant == 4 ? image.pixel(9 + 5, 12 - 3) : image.pixel(12 + 5, 8 - 3);
                    const auto ink = depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, pure ? 255 : 0x78)
                                                 : Pixel{0x1201, 0x3403, 0x5605, std::uint16_t(pure ? 65535 : 0x7807)};
                    check(
                        sample == ink && image.pixel(0, 0) == Pixel{},
                        "actual persistent LINE/CURV RGBA retains exact projected Color64 at full coverage and transparent outside");
                    const auto after = encode_cel(d.data);
                    check(encode_cel(decode_cel(after)) == after, "complete persistent CEL reopens byte exactly");
                    d.undo();
                    check(retas_test::typed_equal(d.data, decode_cel(before)) && !d.can_undo() && d.can_redo() &&
                              d.region_selection == selected,
                          "Undo restores source graph and selection without captured provider state");
                    d.redo();
                    check(retas_test::typed_equal(d.data, linecurve_history_expected(decode_cel(wanted))) &&
                              d.region_selection == selected,
                          "Redo restores complete sparse native graph");
                    if (!alias && variant == 4) {
                        const auto path = std::filesystem::temp_directory_path() /
                                          ("retas-vector-linecurve-" + std::to_string(getpid()) + "-" +
                                           std::to_string(depth) + "-" + std::to_string(owner) + ".cel");
                        d.save(path);
                        auto reopen = decode_cel(read_file(path));
                        std::filesystem::remove(path);
                        check(retas_test::typed_equal(reopen, linecurve_history_expected(decode_cel(wanted))) &&
                                  reopen.composite(depth).same_pixels(d.data.composite(depth)),
                              "actual disk save/reopen retains quadratic taper all-pool CEL and entire RGBA");
                    }
                }
}
void alpha_zero_and_nudge() {
    for (int depth : {32, 64}) {
        auto initial = blank(depth);
        initial.layers[0].common.x = initial.layers[0].common.y = 0;
        Document d(initial);
        LineCurveToolSession s(d, VectorLineCurveKind::Line, settings(0), 0, false);
        const auto r = draw(s, draft(0));
        check(r.performed && d.can_undo() && encode_cel(d.data) == encode_cel(expected(initial, 0, 0)),
              "transparent Color64 still creates native LC topology and history");
        auto image = d.data.composite(depth);
        for (int y = 0; y < 24; ++y)
            for (int x = 0; x < 32; ++x)
                check(image.pixel(x, y) == Pixel{},
                      "complete transparent vector RGBA is an independent all-zero literal");
        auto data = blank(depth);
        data.layers[0].common.x = data.layers[0].common.y = 0;
        LineCurveRawDraft raw{
            VectorLineCurveKind::Line, {128, 128}, {std::numeric_limits<double>::quiet_NaN(), 0}, {128, 128}};
        auto result = apply_line_curve(data, raw, {16, 0, 0, pigment});
        check(result.handled && result.performed,
              "coincident vector LINE ignores inactive control and materializes true native widened endpoints");
        auto a = decode_vector_line_archive(data.layers[0]);
        check(a.vertices[0].value.x == 125 && a.vertices[1].value.x == 131 && a.subcurves[0].value.control_x == 128 &&
                  a.lines[0].value.archived_bounds == VectorBounds{109, 112, 148, 145} &&
                  result.dirty == Rect{5, 6, 6, 5},
              "strict near-coincidence applies A.x-3/E.x+3 then truncates, with native cached bounds and dirty");
        raw.start.x = 128.75;
        raw.end = raw.start;
        data = blank(depth);
        result = apply_line_curve(data, raw, {16, 0, 0, pigment});
        a = decode_vector_line_archive(data.layers[0]);
        check(result.performed && a.vertices[0].value.x == 125 && a.vertices[1].value.x == 131,
              "vector nudge precedes toward-zero integerization of raw doubles");
    }
}
VectorCrosspoint cp(unsigned first, unsigned second, std::array<int, 10> points) {
    VectorCrosspoint c;
    c.words[0] = first;
    c.words[1] = second;
    for (int i = 0; i < 10; ++i)
        c.words[4 + i] = std::bit_cast<unsigned>(points[i]);
    return c;
}
DocumentData weighted_expected(DocumentData d) {
    auto& l = d.layers[0];
    auto a = decode_vector_line_archive(l);
    a.vertices = {
        {0, {128, 128, {0}}, {}}, {1, {149, 149, {2}}, {}}, {2, {143, 133, {2, 3}}, {}}, {3, {136, 129, {0, 3}}, {}}};
    a.subcurves = {{0, {0, 3, 133, 128, 1, {0, 1}}, {}},
                   {2, {2, 1, 146, 141, 3, {5, 6}}, {}},
                   {3, {3, 2, 139, 131, 0, {2, 7}}, {}}};
    a.scales = {{0, {0, 0}, {}},          {1, {0x3f000000, 0x3f800000}, {}}, {2, {0x3f000000, 0}, {}},
                {5, {0x3f800000, 0}, {}}, {6, {0, 0x3f800000}, {}},          {7, {0x3f800000, 0x3f800000}, {}}};
    // Existing independent5B5290 weighted corner fields, translated128 raw.
    // Fan heading order allocates next-start before previous-end at each seam.
    a.crosspoints = {{0, cp(0, 2, {28, 316, 0, 0, 204, -76, 224, -70, 243, -59}), {}},
                     {1, cp(2, 0, {162, -86, 184, -83, 204, -76, 0, 0, 109, 343}), {}},
                     {2, cp(0, 2, {-262, 284, 0, 0, 471, -147, 520, -90, 547, -19}), {}},
                     {3, cp(2, 0, {357, -243, 422, -205, 471, -147, 0, 0, -72, 508}), {}}};
    const std::array<std::array<int, 8>, 3> boxes{{{136, 129, 144, 134, -296, -303, 576, 566},
                                                   {128, 128, 137, 130, -88, -88, 353, 346},
                                                   {143, 133, 150, 150, -289, -299, 582, 582}}};
    for (int id : {0, 1, 3}) {
        VectorModelCurve m;
        m.subcurves = {id == 0 ? 3 : id == 1 ? 0 : 2};
        m.flags = 0;
        m.line = 0;
        m.targets = {-1, -1};
        m.crosspoints = id == 0   ? std::array<int, 2>{0, 3}
                        : id == 1 ? std::array<int, 2>{-1, 1}
                                  : std::array<int, 2>{2, -1};
        m.scalars = boxes[id == 0 ? 0 : id == 1 ? 1 : 2];
        a.models.push_back({id, m, {}});
    }
    VectorLine lc;
    lc.members = {{1, 1}, {0, 1}, {3, 1}};
    lc.half_width_bits = 0x43d80000;
    lc.color = 0;
    lc.archived_bounds = {-296, -303, 582, 582};
    a.lines = {{0, lc, {}}};
    a.high_water = {3, 7, 3, 3, 3, 0};
    Writer t, line, w;
    refs(t, {0, 1, 2, 3});
    refs(t, {1, 0, 3});
    t.u8(0xb1);
    refs(line, {0});
    line.u8(0xb2);
    w.section(t.data);
    w.section(line.data);
    w.u8(0xb3);
    l.planes[0].specific = w.data;
    l.specific = encode_vector_line_archive(a);
    return d;
}
void weighted_profiles() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x24400000u})
            for (unsigned plane : {0x21210001u, 0x21220001u}) {
                auto initial = blank(depth, owner, plane);
                Document d(initial);
                LineToolSettings options;
                options.pen_width_px = 54;
                options.in_on = options.out_on = 1;
                options.in_length_px = options.out_length_px = 2;
                const LineCurveRawDraft seed{VectorLineCurveKind::Quadratic, {128, 128}, {149, 128}, {149, 149}};
                LineCurveToolSession tool(d, seed.kind, options, 0, false);
                const auto r = draw(tool, seed);
                const auto wanted = encode_cel(weighted_expected(initial));
                check(r.handled && r.performed && r.dirty == Rect{-19, -19, 57, 57} &&
                          r.document_damage == Rect{-14, -22, 57, 57},
                      "weighted native partition and CP bounds retain negative toward-zero dirty arithmetic");
                if (encode_cel(d.data) != wanted) {
                    auto a = decode_vector_line_archive(d.data.layers[0]);
                    std::cerr << "weighted H";
                    for (int h : a.high_water)
                        std::cerr << ' ' << h;
                    std::cerr << "\n";
                    for (auto v : a.models) {
                        std::cerr << "m" << v.index << " cp" << v.value.crosspoints[0] << ',' << v.value.crosspoints[1]
                                  << " bounds ";
                        for (int i : v.value.scalars)
                            std::cerr << i << ',';
                        std::cerr << "\n";
                    }
                    for (auto c : a.crosspoints) {
                        std::cerr << "cp" << c.index << ' ';
                        for (unsigned i : c.value.words)
                            std::cerr << std::bit_cast<int>(i) << ',';
                        std::cerr << "\n";
                    }
                }
                check(
                    encode_cel(d.data) == wanted,
                    "entire independent weighted CEL matches sparse Models1/0/3, SC0/3/2, Scale0/1/2/5/6/7, CP0..3 and poolH");
                check(!d.data.has_unrendered_content(),
                      "stored variable profiles are accepted by real native Line renderer");
                const auto image = d.data.composite(depth);
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x)
                        check(image.pixel(x, y) == Pixel{},
                              "all-zero Color64 weighted CP graph has complete independent transparent RGBA");
                d.undo();
                check(retas_test::typed_equal(d.data, initial) && !d.can_undo(),
                      "weighted curve CP/normalizer is one reversible graph transaction");
                d.redo();
                check(retas_test::typed_equal(d.data, linecurve_history_expected(decode_cel(wanted))) &&
                          encode_cel(decode_cel(wanted)) == wanted,
                      "weighted persisted endpoints and sparse pools redo and reopen exactly");
            }
}
void errors_and_stale() {
    for (int variant = 0; variant < 8; ++variant) {
        Document d(blank(64));
        if (variant == 0)
            d.data.layers[0].common.flags[0] = 1;
        if (variant == 1)
            d.data.active_plane()->common.flags[0] = 1;
        if (variant == 2)
            d.data.active_plane()->common.flags[1] = 0;
        if (variant == 3)
            d.data.active_plane()->common.resolution = 72;
        if (variant == 4)
            d.data.layers[0].specific.resize(1);
        if (variant == 5)
            d.data.active_plane()->specific.resize(1);
        if (variant == 6)
            d.data.layers[0].common.depth = 8;
        if (variant == 7)
            d.data.active_plane()->common.width = 1;
        const auto before = encode_cel(d.data);
        const auto r = apply_line_curve(d.data, draft(1), {16, 0, 0, pigment});
        check(!r.handled && !r.performed && !r.error.empty() && encode_cel(d.data) == before && !d.can_undo(),
              "invalid native target or consumed graph rejects atomically");
    }
    Document d(blank(64));
    d.region_selection.state = SelectionLayerState::VectorIndicated;
    auto before = encode_cel(d.data);
    bool rejected{};
    try {
        LineCurveToolSession s(d, VectorLineCurveKind::Line, settings(0), pigment, false);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && encode_cel(d.data) == before && !d.can_undo(),
          "state4 requires an explicit actual raster indication before public session capture");
    d.set_region_selection(rectangle_selection({7, 7, 6, 2}));
    auto selected = project_selection(d.region_selection, {5, -3}, 32, 24);
    const auto scoped = apply_line_curve(d.data, draft(0), {16, 0, 0, pigment}, selected);
    check(!scoped.handled && !scoped.performed && encode_cel(d.data) == before,
          "vector public legacy RasterSelection does not substitute native geometry replacement");
    for (int mutation = 0; mutation < 5; ++mutation) {
        Document now(blank(64));
        LineCurveToolSession s(now, VectorLineCurveKind::Quadratic, settings(1), pigment, false);
        s.begin_raw(draft(1).start);
        s.release_endpoint_raw(draft(1).end);
        if (mutation == 0)
            now.data.layers[0].specific.push_back(0xff);
        if (mutation == 1)
            now.data.active_plane()->specific.push_back(0xaa);
        if (mutation == 2)
            now.data.layers[0].runtime_vector_high_water[0] = 7;
        if (mutation == 3)
            now.data.active_plane()->family = 0x21220001;
        if (mutation == 4)
            now.set_region_selection(full_selection(32, 24));
        const auto held = encode_cel(now.data);
        const auto r = s.commit_control_raw(draft(1).control);
        check(r.stale && !r.performed && s.finished() && encode_cel(now.data) == held && !now.can_undo(),
              "captured vector graph, allocator, alias or selection changes refuse stale publication");
    }
    auto source = blank(64);
    before = encode_cel(source);
    std::stop_source stop;
    stop.request_stop();
    const auto cancelled = apply_line_curve(source, draft(4), {16, 64, 64, pigment}, {}, stop.get_token());
    check(cancelled.cancelled && !cancelled.performed && encode_cel(source) == before,
          "pre-cancel preserves complete vector source");
}
DocumentData selected_line_expected(DocumentData d, std::uint64_t color) {
    // Independent5C8B80 rectangle transitions at raw160/224,5D6DB0
    // endpoint cut records and5D0D30 directed selected-run copy into fresh owner.
    auto& l = d.layers[0];
    auto a = decode_vector_line_archive(l);
    a.vertices = {{0, {160, 128, {0}}, {}}, {1, {224, 128, {0}}, {}}};
    a.subcurves = {{0, {0, 1, 192, 128, 0, {}}, {}}};
    VectorModelCurve m;
    m.flags = 0x33;
    m.line = 0;
    m.subcurves = {0};
    m.targets = {-1, -1};
    m.crosspoints = {0, 1};
    m.scalars = {160, 128, 225, 129, 144, 112, 241, 145};
    a.models = {{0, m, {}}};
    VectorCrosspoint start, end;
    start.words = {1, 1, 0, 0, 160, 144, 0, 0, 160, 128, 0, 0, 160, 112};
    end.words = {1, 1, 0x3f800000, 0x3f800000, 224, 112, 0, 0, 224, 128, 0, 0, 224, 144};
    a.crosspoints = {{0, start, {}}, {1, end, {}}};
    VectorLine line;
    line.members = {{0, 1}};
    line.half_width_bits = 0x41800000;
    line.color = color;
    line.archived_bounds = {144, 112, 241, 145};
    a.lines = {{0, line, {}}};
    a.high_water = {1, -1, 0, 0, 1, 0};
    Writer top, list, w;
    refs(top, {0, 1});
    refs(top, {0});
    top.u8(0xb1);
    refs(list, {0});
    list.u8(0xb2);
    w.section(top.data);
    w.section(list.data);
    w.u8(0xb3);
    l.planes[0].specific = w.data;
    l.specific = encode_vector_line_archive(a);
    return d;
}
void selected_rectangle() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x24400000u})
            for (unsigned plane : {0x21210001u, 0x21220001u}) {
                const auto input = blank(depth, owner, plane), wanted = selected_line_expected(input, pigment);
                Document d(input);
                const auto selection = rectangle_selection({10, 7, 4, 3}, {5, -3});
                d.set_region_selection(selection);
                const auto before = encode_cel(input);
                LineCurveToolSession session(d, VectorLineCurveKind::Line, settings(0), pigment, false);
                auto r = draw(session, draft(0));
                check(r.handled && r.performed && r.dirty == Rect{7, 7, 11, 3} &&
                          r.document_damage == Rect{12, 4, 11, 3} && d.can_undo() && d.region_selection == selection,
                      "selected ordinary LINE uses native temporary source bounds and one actual graph transaction");
                check(
                    encode_cel(d.data) == encode_cel(wanted),
                    "selected ordinary LINE complete CEL has independently authored CP0/1, physical MC/SC/LC0, owner lists, sparse H and native cut flags");
                const auto actual = d.data.composite(depth), oracle = wanted.composite(depth);
                check(actual.same_pixels(oracle) && actual.pixel(17, 5).a != 0 && actual.pixel(14, 5).a == 0 &&
                          actual.pixel(20, 5).a == 0,
                      "actual selected LINE full RGBA contains only the selected center run with native CP endpoints");
                check(decode_cel(encode_cel(d.data)).composite(depth).same_pixels(actual),
                      "selected ordinary LINE persistent replay retains the complete actual image");
                d.undo();
                check(retas_test::typed_equal(d.data, decode_cel(before)) && !d.can_undo() && d.can_redo(),
                      "selected ordinary LINE Undo restores source wire and old ownership");
                d.redo();
                check(retas_test::typed_equal(d.data, linecurve_history_expected(wanted)),
                      "selected ordinary LINE Redo restores all cut/profile/cache fields");
            }
}
DocumentData selected_whole_expected(DocumentData input, int variant, std::uint64_t color) {
    // 5D0D30 clones each physical SC into fresh destination pools. Our existing
    // independent Line-to-Paint oracle has that same directed-copy ordering.
    // Re-use its literal base records, retaining this actual Vert owner's tails.
    auto clone = decode_vector_paint_archive(
                     expected(blank(input.layers[0].common.depth, 0x21200000, 0x21110001), variant, color).layers[0])
                     .base;
    auto& l = input.layers[0];
    auto a = decode_vector_line_archive(l);
    a.vertices = clone.vertices;
    a.scales = clone.scales;
    a.subcurves = clone.subcurves;
    a.models = clone.models;
    a.crosspoints = clone.crosspoints;
    a.lines = clone.lines;
    a.high_water = clone.high_water;
    for (auto& m : a.models) {
        m.value.target_kinds = {};
        m.value.targets = {-1, -1};
    }
    Writer top, list, w;
    std::vector<int> vertices;
    for (const auto& v : a.vertices)
        vertices.push_back(v.index);
    refs(top, vertices);
    refs(top, {0});
    top.u8(0xb1);
    refs(list, {0});
    list.u8(0xb2);
    w.section(top.data);
    w.section(list.data);
    w.u8(0xb3);
    l.planes[0].specific = w.data;
    l.specific = encode_vector_line_archive(a);
    return input;
}
void selected_whole() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x24400000u, 0x21200000u, 0x20800000u})
            for (bool alias : {false, true})
                for (int state : {2, 3, 4})
                    for (int density : {1, 4})
                        for (int variant : {0, 1, 3, 4}) {
                            if (state == 2 && density != 1)
                                continue;
                            const bool pure = owner == 0x21200000 || owner == 0x20800000;
                            auto initial =
                                blank(depth, owner,
                                      pure ? (alias ? 0x21120001 : 0x21110001) : (alias ? 0x21220001 : 0x21210001));
                            Document d(initial);
                            RegionSelection selection;
                            selection.state = SelectionLayerState(state);
                            selection.origin = {5, -3};
                            selection.bounds = {0, 0, 32 * density, 24 * density};
                            selection.carrier_size = {32 * density, 24 * density};
                            if (state != 2) {
                                auto mask = std::make_shared<BinaryMask>(32 * density, 24 * density);
                                for (int y = 0; y < 24 * density; ++y)
                                    for (int x = 0; x < 32 * density; ++x)
                                        mask->set(x, y);
                                selection.mask = mask;
                            }
                            d.set_region_selection(selection);
                            const auto packet = prepare_vector_line_selection(d.region_selection, d.data.base.dpi,
                                                                              d.data.base.dpi * density);
                            const auto before = encode_cel(d.data);
                            std::optional<LineCurveToolSession> session;
                            if (state != 4 && density == 1)
                                session.emplace(d, draft(variant).kind, settings(variant), pigment, false);
                            else
                                session.emplace(d, draft(variant).kind, settings(variant), pigment, false, packet);
                            const auto r = draw(*session, draft(variant));
                            const auto wanted =
                                encode_cel(pure ? expected(initial, variant, pigment | 0xffff000000000000ull)
                                                : selected_whole_expected(initial, variant, pigment));
                            check(
                                r.handled && r.performed && !r.changed_pixels &&
                                    r.dirty == Rect{7, 7, 11, variant == 1 || variant == 4 ? 11 : 3} && d.can_undo(),
                                "actual rectangle/mask/state4 LINE/CURV selected whole geometry routes through temporary source and raw source damage");
                            check(
                                encode_cel(d.data) == wanted,
                                "selected ordinary/Pure quadratic/taper complete CEL matches independent fresh directed-copy SC/profile allocation, ordered owner references and pool H");
                            const auto image = d.data.composite(depth), oracle = decode_cel(wanted).composite(depth);
                            check(
                                image.same_pixels(oracle) && image.pixel(0, 0) == Pixel{},
                                "selected1x/4x native raster indications retain complete actual LINE/CURV RGBA and replay");
                            d.undo();
                            check(retas_test::typed_equal(d.data, decode_cel(before)) && !d.can_undo() && d.can_redo(),
                                  "whole selected LINE/CURV produces one reversible graph history item");
                            d.redo();
                            check(
                                retas_test::typed_equal(d.data, linecurve_history_expected(decode_cel(wanted))) &&
                                    d.region_selection == selection,
                                "whole selected LINE/CURV Redo preserves actual indication and all persistent fields");
                        }
}
void selected_atomic() {
    for (int state : {2, 3, 4}) {
        auto initial = blank(64);
        Document d(initial);
        RegionSelection selection = rectangle_selection({10, 7, 4, 3}, {5, -3});
        selection.state = SelectionLayerState(state);
        if (state != 2) {
            auto mask = std::make_shared<BinaryMask>(32, 24);
            for (int y = 7; y < 10; ++y)
                for (int x = 10; x < 14; ++x)
                    mask->set(x, y);
            selection.mask = mask;
            selection.carrier_size = {32, 24};
        }
        d.set_region_selection(selection);
        const auto packet = prepare_vector_line_selection(d.region_selection, d.data.base.dpi, d.data.base.dpi);
        const auto original = encode_cel(d.data);
        d.commit(d.data, "existing redo");
        d.undo();
        LineCurveToolSession stale(d, VectorLineCurveKind::Quadratic, settings(1), pigment, false, packet);
        stale.begin_raw(draft(1).start);
        stale.release_endpoint_raw(draft(1).end);
        d.set_region_selection(selection);
        const auto r = stale.commit_control_raw(draft(1).control);
        check(
            r.stale && !r.performed && stale.finished() && encode_cel(d.data) == original && !d.can_undo() &&
                d.can_redo(),
            "selected LINE/CURV generation invalidation preserves entire source and existing redo even for equal indicated bits");
        std::stop_source stopped;
        stopped.request_stop();
        auto cancelled = apply_line_curve_selected(d.data, draft(0), {16, 0, 0, pigment}, packet, stopped.get_token());
        check(cancelled.cancelled && !cancelled.performed && encode_cel(d.data) == original && !d.can_undo() &&
                  d.can_redo(),
              "pre-cancelled selected production path preserves all wire/H and old redo");
        auto other = selection;
        other.origin[0]++;
        d.set_region_selection(other);
        bool denied{};
        try {
            LineCurveToolSession invalid(d, VectorLineCurveKind::Line, settings(0), pigment, false, packet);
        } catch (const std::invalid_argument&) {
            denied = true;
        }
        check(denied && encode_cel(d.data) == original && !d.can_undo() && d.can_redo(),
              "explicit raster indication with different origin rejects before session Document snapshot");
        if (selection.mask) {
            auto equivalent = selection;
            equivalent.mask = std::make_shared<const BinaryMask>(*selection.mask);
            d.set_region_selection(equivalent);
            denied = false;
            try {
                LineCurveToolSession invalid(d, VectorLineCurveKind::Line, settings(0), pigment, false, packet);
            } catch (const std::invalid_argument&) {
                denied = true;
            }
            check(denied && encode_cel(d.data) == original && !d.can_undo() && d.can_redo(),
                  "equal bits with a different actual mask identity cannot reuse a captured selected packet");
        }
        auto changed = d.data;
        changed.base.dpi *= 2;
        const auto before = encode_cel(changed);
        auto mismatch = apply_line_curve_selected(changed, draft(0), {16, 0, 0, pigment}, packet);
        check(!mismatch.handled && !mismatch.performed && !mismatch.error.empty() && encode_cel(changed) == before,
              "selected public direct packet rejects incompatible document DPI without publication");
    }
    for (int state : {3, 4}) {
        Document d(blank(64));
        RegionSelection empty;
        empty.state = SelectionLayerState(state);
        empty.bounds = {0, 0, 32, 24};
        empty.origin = {5, -3};
        empty.mask = std::make_shared<BinaryMask>(32, 24);
        empty.carrier_size = {32, 24};
        d.set_region_selection(empty);
        const auto packet = prepare_vector_line_selection(d.region_selection, d.data.base.dpi, d.data.base.dpi);
        const auto before = encode_cel(d.data);
        LineCurveToolSession s(d, VectorLineCurveKind::Line, settings(0), pigment, false, packet);
        const auto result = draw(s, draft(0));
        check(result.handled && !result.performed && encode_cel(d.data) == before && !d.can_undo(),
              "real zero mask indication is a graph no-op and never substitutes its bounding rectangle");
    }
    auto source = blank(64);
    auto archive = decode_vector_line_archive(source.layers[0]);
    archive.layer_suffix.resize(5003);
    source.layers[0].specific = encode_vector_line_archive(archive);
    Document late(source);
    late.set_region_selection(rectangle_selection({10, 7, 4, 3}, {5, -3}));
    late.commit(late.data, "old selected redo");
    late.undo();
    const auto before = encode_cel(late.data);
    const auto cursor = late.data.layers[0].runtime_vector_high_water;
    LineCurveToolSession pending(late, VectorLineCurveKind::Line, settings(0), pigment, false);
    pending.begin_raw(draft(0).start);
    std::stop_source stop;
    watched = source.layers[0].specific.size();
    copies = 0;
    stop_copy = 3;
    allocation_stop = &stop;
    const auto cancelled = pending.release_endpoint_raw(draft(0).end, stop.get_token());
    watched = stop_copy = 0;
    allocation_stop = nullptr;
    check(
        stop.stop_requested() && copies == 3 && cancelled.cancelled && !cancelled.performed &&
            encode_cel(late.data) == before && late.data.layers[0].runtime_vector_high_water == cursor &&
            !late.can_undo() && late.can_redo(),
        "selected real pair is discarded when stop arrives during transaction rollback snapshot before graph move, retaining old redo and runtime H");
}
void selected_active_child() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x24400000u})
            for (unsigned alias : {0x21210001u, 0x21220001u}) {
                auto input = expected(blank(depth, owner, 0x21210001), 0, 0xffff00000000ffffull);
                auto empty = blank(depth, owner, alias);
                input.layers[0].planes.push_back(empty.layers[0].planes[0]);
                input.layers[0].current_plane = 1;
                auto wanted = input;
                auto& l = wanted.layers[0];
                auto a = decode_vector_line_archive(l),
                     new_line = decode_vector_line_archive(selected_line_expected(empty, pigment).layers[0]);
                // Independent append into the nonzero active child, preserving first-child
                // pool IDs0/1, old LC0 and its topology/opaque tails byte-for-byte.
                for (auto record : new_line.vertices) {
                    record.index += 2;
                    record.value.subcurves = {1};
                    a.vertices.push_back(record);
                }
                auto sc = new_line.subcurves[0];
                sc.index = 1;
                sc.value.vertex_a = 2;
                sc.value.vertex_b = 3;
                sc.value.model = 1;
                a.subcurves.push_back(sc);
                auto model = new_line.models[0];
                model.index = 1;
                model.value.subcurves = {1};
                model.value.line = 1;
                a.models.push_back(model);
                a.crosspoints = new_line.crosspoints;
                auto line = new_line.lines[0];
                line.index = 1;
                line.value.members = {{1, 1}};
                a.lines.push_back(line);
                a.high_water = {3, -1, 1, 1, 1, 1};
                l.specific = encode_vector_line_archive(a);
                Writer top, list, w;
                refs(top, {2, 3});
                refs(top, {1});
                top.u8(0xb1);
                refs(list, {1});
                list.u8(0xb2);
                w.section(top.data);
                w.section(list.data);
                w.u8(0xb3);
                l.planes[1].specific = w.data;
                Document d(input);
                d.set_region_selection(rectangle_selection({10, 7, 4, 3}, {5, -3}));
                const auto before = encode_cel(input), old_child = input.layers[0].planes[0].specific;
                LineCurveToolSession s(d, VectorLineCurveKind::Line, settings(0), pigment, false);
                const auto r = draw(s, draft(0));
                check(
                    r.performed && encode_cel(d.data) == encode_cel(wanted) &&
                        d.data.layers[0].planes[0].specific == old_child && d.data.layers[0].current_plane == 1,
                    "selected real paired destination is the original active child ordinal with complete independent old/new pools and ownership");
                check(d.data.composite(depth).same_pixels(wanted.composite(depth)) &&
                          encode_cel(decode_cel(encode_cel(d.data))) == encode_cel(wanted),
                      "nonzero selected child retains complete actual combined RGBA and persistent replay");
                d.undo();
                check(retas_test::typed_equal(d.data, decode_cel(before)) && !d.can_undo(),
                      "selected active-child Undo restores both original children and shared allocator state");
                d.redo();
                check(retas_test::typed_equal(d.data, linecurve_history_expected(wanted)),
                      "selected active-child Redo restores exact ordinary parent/child alias output");
            }
}
DocumentData selected_holes_expected(DocumentData d, std::uint64_t color) {
    auto& l = d.layers[0];
    auto a = decode_vector_line_archive(l);
    // At exit the selected physical cell is one mask unit before the sampled
    // cut. Ten-step hints give direction(-1,+/-10), not an ideal rectangle
    // normal. Independent PC53/F32 atan/gap/cot/inverse evaluation yields
    // t bits3f799999/3f79999a and floor(E-1.6)==E-2 on both densities.
    for (int i = 0; i < 2; ++i) {
        const int first = i ? 320 : 96, last = i ? 384 : 160, v = 2 * i;
        a.vertices.push_back({v, {first, 128, {i}}, {}});
        a.vertices.push_back({v + 1, {last, 128, {i}}, {}});
        a.subcurves.push_back({i, {v, v + 1, (first + last) / 2, 128, i, {}}, {}});
        VectorModelCurve m;
        m.flags = 0x33;
        m.line = i;
        m.subcurves = {i};
        m.targets = {-1, -1};
        m.crosspoints = {v, v + 1};
        m.scalars = {first, 128, last + 1, 129, first - 16, 112, last + 17, 145};
        a.models.push_back({i, m, {}});
        VectorCrosspoint start, end;
        start.words = {1, 1, 0, 0, unsigned(first), 144, 0, 0, unsigned(first), 128, 0, 0, unsigned(first), 112};
        end.words = {1, 1, 0x3f799999,         0x3f79999a, unsigned(last - 2), 112, 0, 0, unsigned(last), 128,
                     0, 0, unsigned(last - 2), 144};
        a.crosspoints.push_back({v, start, {}});
        a.crosspoints.push_back({v + 1, end, {}});
        VectorLine line;
        line.members = {{i, 1}};
        line.half_width_bits = 0x41800000;
        line.color = color;
        line.archived_bounds = {first - 16, 112, last + 17, 145};
        a.lines.push_back({i, line, {}});
    }
    a.high_water = {3, -1, 1, 1, 3, 1};
    Writer top, list, w;
    refs(top, {0, 1, 2, 3});
    refs(top, {0, 1});
    top.u8(0xb1);
    refs(list, {0, 1});
    list.u8(0xb2);
    w.section(top.data);
    w.section(list.data);
    w.u8(0xb3);
    l.planes[0].specific = w.data;
    l.specific = encode_vector_line_archive(a);
    return d;
}
void selected_mask_holes() {
    for (int depth : {32, 64})
        for (int state : {3, 4})
            for (int density : {1, 4}) {
                const auto initial = blank(depth), wanted = selected_holes_expected(initial, pigment);
                Document d(initial);
                RegionSelection selection;
                selection.state = SelectionLayerState(state);
                selection.origin = {5, -13};
                selection.bounds = {0, 0, 32 * density, 64 * density};
                selection.carrier_size = {32 * density, 64 * density};
                auto mask = std::make_shared<BinaryMask>(32 * density, 64 * density);
                // The physical indication contains two four-pixel vertical strips. Native
                // floor(deltaOrigin*forward) places the curve at physical row18/42 for
                // 1x/4x;ten-step hints stay on vertical edges there.64/256 F32
                // samples and the skip4 rule encounter raw96/160/320/384 exactly.
                for (int y = 0; y < 64 * density; ++y)
                    for (int x = 0; x < 32 * density; ++x)
                        if ((x >= 6 * density && x < 10 * density) || (x >= 20 * density && x < 24 * density))
                            mask->set(x, y);
                selection.mask = mask;
                d.set_region_selection(selection);
                const auto packet =
                    prepare_vector_line_selection(d.region_selection, d.data.base.dpi, d.data.base.dpi * density);
                const auto before = encode_cel(d.data);
                LineCurveToolSession s(d, VectorLineCurveKind::Line, settings(0), pigment, false, packet);
                const auto r = draw(s, {VectorLineCurveKind::Line, {0, 128}, {}, {512, 128}});
                if (!r.performed || encode_cel(d.data) != encode_cel(wanted)) {
                    std::cerr << "maskholes " << depth << ' ' << state << ' ' << density << " performed " << r.performed
                              << " dirty " << r.dirty.x << ',' << r.dirty.y << ',' << r.dirty.width << ','
                              << r.dirty.height << " error " << r.error << '\n';
                    auto a = decode_vector_line_archive(d.data.layers[0]);
                    for (auto m : a.models) {
                        std::cerr << "MC " << m.index << " flags " << m.value.flags << " cp " << m.value.crosspoints[0]
                                  << ',' << m.value.crosspoints[1] << " box ";
                        for (int q : m.value.scalars)
                            std::cerr << q << ',';
                        std::cerr << '\n';
                    }
                    for (auto c : a.crosspoints) {
                        std::cerr << "CP " << c.index << ' ';
                        for (unsigned q : c.value.words)
                            std::cerr << std::bit_cast<int>(q) << ',';
                        std::cerr << '\n';
                    }
                }
                check(
                    r.performed && r.dirty == Rect{-1, 7, 35, 3} && encode_cel(d.data) == encode_cel(wanted),
                    "native state3/4 actual1x/4x mask holes produce two selected LCs with independent complete CP/cache/H/owner CEL literal");
                const auto image = d.data.composite(depth);
                check(
                    image.same_pixels(wanted.composite(depth)) && image.pixel(13, 5).a != 0 &&
                        image.pixel(27, 5).a != 0 && image.pixel(20, 5).a == 0 && image.pixel(6, 5).a == 0,
                    "actual stored selected mask has transparent interior hole and both native cut runs in complete RGBA");
                d.undo();
                check(retas_test::typed_equal(d.data, decode_cel(before)) && !d.can_undo(),
                      "mask-hole native replacement is a single reversible graph transaction");
                d.redo();
                check(retas_test::typed_equal(d.data, linecurve_history_expected(wanted)) &&
                          decode_cel(encode_cel(d.data))
                              .composite(depth)
                              .same_pixels(retas_test::typed_fields(wanted).composite(depth)),
                      "mask-hole complete topology survives Redo and disk-format replay");
            }
}
DocumentData selected_pure_expected(DocumentData d, bool holes, std::uint64_t color) {
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    const auto literal = holes ? selected_holes_expected(blank(l.common.depth), color)
                               : selected_line_expected(blank(l.common.depth), color);
    auto graph = decode_vector_line_archive(literal.layers[0]);
    a.base.vertices = graph.vertices;
    a.base.scales = graph.scales;
    a.base.subcurves = graph.subcurves;
    a.base.models = graph.models;
    a.base.crosspoints = graph.crosspoints;
    a.base.lines = graph.lines;
    a.base.high_water = graph.high_water;
    a.border.vertices.clear();
    a.border.models.clear();
    a.regions[0].value.holes.clear();
    a.loops.clear();
    // 5C3DD0 equal bbox-extent keys consume reverse discovery order: with
    // two equal open MCs, physicalMC1 owns Loop0 and MC0 owns Loop1. The
    // target Region repair's same-key hole event pass retains holes1,0.
    for (const auto& v : graph.vertices)
        a.border.vertices.push_back(v.index);
    for (auto& m : a.base.models) {
        const int id = m.index, loop = holes ? 1 - id : id;
        m.value.target_kinds = {};
        m.value.targets = {loop, loop};
        a.border.models.push_back(id);
        a.regions[0].value.holes.push_back(loop);
        a.loops.push_back({loop,
                           {{{id, 1}, {id, 0}},
                            0,
                            {m.value.scalars[0], m.value.scalars[1], m.value.scalars[2], m.value.scalars[3]},
                            {}},
                           {}});
    }
    std::ranges::sort(a.loops, {}, &VectorPoolRecord<VectorArchiveLoop>::index);
    a.face_high_water[0] = holes ? 1 : 0;
    Writer w;
    refs(w, holes ? std::vector<int>{0, 1} : std::vector<int>{0});
    w.u8(0xb3);
    l.planes[0].specific = w.data;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
void selected_pure() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u})
            for (unsigned alias : {0x21110001u, 0x21120001u})
                for (int state : {2, 3, 4})
                    for (int density : {1, 4}) {
                        if (state == 2 && density != 1)
                            continue;
                        const bool holes = state != 2;
                        const auto initial = blank(depth, owner, alias),
                                   wanted = selected_pure_expected(initial, holes, pigment | 0xffff000000000000ull);
                        Document d(initial);
                        RegionSelection selection;
                        if (state == 2)
                            selection = rectangle_selection({10, 7, 4, 3}, {5, -3});
                        else {
                            selection.state = SelectionLayerState(state);
                            selection.origin = {5, -13};
                            selection.bounds = {0, 0, 32 * density, 64 * density};
                            selection.carrier_size = {32 * density, 64 * density};
                            auto mask = std::make_shared<BinaryMask>(32 * density, 64 * density);
                            for (int y = 0; y < 64 * density; ++y)
                                for (int x = 0; x < 32 * density; ++x)
                                    if ((x >= 6 * density && x < 10 * density) ||
                                        (x >= 20 * density && x < 24 * density))
                                        mask->set(x, y);
                            selection.mask = mask;
                        }
                        d.set_region_selection(selection);
                        const auto packet = prepare_vector_line_selection(d.region_selection, d.data.base.dpi,
                                                                          d.data.base.dpi * density);
                        LineCurveToolSession session(d, VectorLineCurveKind::Line, settings(0), pigment, false, packet);
                        const auto before = encode_cel(d.data);
                        const auto r =
                            draw(session, holes ? LineCurveRawDraft{VectorLineCurveKind::Line, {0, 128}, {}, {512, 128}}
                                                : draft(0));
                        if (encode_cel(d.data) != encode_cel(wanted)) {
                            std::cerr << "Pure selected mismatch " << depth << ' ' << owner << ' ' << alias << ' '
                                      << state << ' ' << density << " error " << r.error << '\n';
                            const auto a = decode_vector_paint_archive(d.data.layers[0]);
                            for (auto model : a.base.models)
                                std::cerr << "MC " << model.index << " flags " << model.value.flags << " targets "
                                          << model.value.targets[0] << ',' << model.value.targets[1] << " LC "
                                          << model.value.line << '\n';
                            for (auto loop : a.loops) {
                                std::cerr << "Loop " << loop.index << " R " << loop.value.region << " members ";
                                for (auto m : loop.value.members)
                                    std::cerr << m.model << ':' << m.selector << ',';
                                std::cerr << '\n';
                            }
                            for (auto region : a.regions) {
                                std::cerr << "Region " << region.index << " holes ";
                                for (int h : region.value.holes)
                                    std::cerr << h << ',';
                                std::cerr << '\n';
                            }
                            std::cerr << "faceH ";
                            for (int h : a.face_high_water)
                                std::cerr << h << ',';
                            std::cerr << "\n";
                        }
                        check(
                            r.performed && encode_cel(d.data) == encode_cel(wanted) &&
                                r.dirty == (holes ? Rect{-1, 7, 35, 3} : Rect{7, 7, 11, 3}) &&
                                !d.data.has_unrendered_content(),
                            "actual Pure selected create1/conversion/rerun produces independent complete CP/H/LC/Loop/Region/Border ownership CEL for all aliases/depths/states/densities");
                        const auto image = d.data.composite(depth);
                        check(
                            image.same_pixels(wanted.composite(depth)) && image.pixel(holes ? 13 : 17, 5).a == 65535 &&
                                image.pixel(holes ? 20 : 14, 5).a == 0,
                            "actual Pure selected output retains projected opaque Color64, native endpoint masks and transparent hole in whole RGBA");
                        check(encode_cel(decode_cel(encode_cel(d.data))) == encode_cel(wanted),
                              "selected Pure complete topology persists through actual CEL replay");
                        d.undo();
                        check(retas_test::typed_equal(d.data, decode_cel(before)) && !d.can_undo() && d.can_redo(),
                              "selected Pure extraction/conversion is one reversible public transaction");
                        d.redo();
                        check(retas_test::typed_equal(d.data, linecurve_history_expected(wanted)) &&
                                  d.region_selection == selection,
                              "selected Pure Redo restores exact material/geometry and original indication");
                    }
}
void selected_pure_active_child() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u})
            for (unsigned alias : {0x21110001u, 0x21120001u}) {
                auto input = expected(blank(depth, owner, 0x21110001), 0, 0xffff00000000ffffull);
                auto a = decode_vector_paint_archive(input.layers[0]);
                for (auto& v : a.base.vertices)
                    v.value.y += 128;
                for (auto& sc : a.base.subcurves)
                    sc.value.control_y += 128;
                for (auto& m : a.base.models)
                    for (int i : {1, 3, 5, 7})
                        m.value.scalars[i] += 128;
                for (auto& lc : a.base.lines) {
                    lc.value.archived_bounds.top += 128;
                    lc.value.archived_bounds.bottom += 128;
                }
                a.loops[0].value.archived_bounds.top += 128;
                a.loops[0].value.archived_bounds.bottom += 128;
                input.layers[0].specific = encode_vector_paint_archive(a);
                input.layers[0].planes.push_back(blank(depth, owner, alias).layers[0].planes[0]);
                input.layers[0].current_plane = 1;
                auto wanted = input;
                auto& l = wanted.layers[0];
                const auto literal = decode_vector_paint_archive(
                    selected_pure_expected(blank(depth, owner, alias), false, pigment | 0xffff000000000000ull)
                        .layers[0]);
                for (auto v : literal.base.vertices) {
                    v.index += 2;
                    v.value.subcurves = {1};
                    a.base.vertices.push_back(v);
                }
                auto sc = literal.base.subcurves[0];
                sc.index = 1;
                sc.value.vertex_a = 2;
                sc.value.vertex_b = 3;
                sc.value.model = 1;
                a.base.subcurves.push_back(sc);
                auto m = literal.base.models[0];
                m.index = 1;
                m.value.subcurves = {1};
                m.value.line = 1;
                m.value.targets = {1, 1};
                a.base.models.push_back(m);
                a.base.crosspoints = literal.base.crosspoints;
                auto line = literal.base.lines[0];
                line.index = 1;
                line.value.members = {{1, 1}};
                a.base.lines.push_back(line);
                a.base.high_water = {3, -1, 1, 1, 1, 1};
                a.border.vertices = {0, 1, 2, 3};
                a.border.models = {0, 1};
                a.regions[0].value.holes = {0, 1};
                auto loop = literal.loops[0];
                loop.index = 1;
                loop.value.members = {{1, 1}, {1, 0}};
                a.loops.push_back(loop);
                a.face_high_water[0] = 1;
                l.specific = encode_vector_paint_archive(a);
                Writer links;
                refs(links, {1});
                links.u8(0xb3);
                l.planes[1].specific = links.data;
                Document d(input);
                d.set_region_selection(rectangle_selection({10, 7, 4, 3}, {5, -3}));
                const auto before = encode_cel(input), first_child = input.layers[0].planes[0].specific;
                LineCurveToolSession s(d, VectorLineCurveKind::Line, settings(0), pigment, false);
                const auto r = draw(s, draft(0));
                check(
                    r.performed && encode_cel(d.data) == encode_cel(wanted) &&
                        d.data.layers[0].planes[0].specific == first_child && d.data.layers[0].current_plane == 1,
                    "Pure selected occurrence map uses the original nonzero active child and preserves old different-row LC/Loop in entire independent CEL");
                const auto image = d.data.composite(depth);
                check(
                    image.same_pixels(wanted.composite(depth)) && image.pixel(17, 13).a != 0 &&
                        image.pixel(17, 5).a != 0 && image.pixel(14, 5).a == 0,
                    "actual Pure selected active-child converter retains both old and selected row plus transparent excluded endpoint");
                d.undo();
                check(retas_test::typed_equal(d.data, decode_cel(before)) && !d.can_undo(),
                      "Pure selected active-child Undo restores all original shared pools and child wires");
                d.redo();
                check(retas_test::typed_equal(d.data, linecurve_history_expected(wanted)) &&
                          decode_cel(encode_cel(d.data)).composite(depth).same_pixels(image),
                      "Pure selected active-child ownership persists through Redo and complete CEL/RGBA replay");
            }
}
void selected_direct() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x21200000u}) {
            const bool pure = owner == 0x21200000;
            auto d = blank(depth, owner, pure ? 0x21110001 : 0x21210001);
            const auto before = encode_cel(d);
            const auto region = rectangle_selection({10, 7, 4, 3}, {5, -3});
            const auto packet = prepare_vector_line_selection(region, d.base.dpi, d.base.dpi);
            const auto r = apply_line_curve_selected(d, draft(0), {16, 0, 0, pigment}, packet);
            const auto wanted = pure ? selected_pure_expected(blank(depth, owner, 0x21110001), false, pigment)
                                     : selected_line_expected(blank(depth), pigment);
            check(
                r.handled && r.performed && encode_cel(d) == encode_cel(wanted) && before != encode_cel(d),
                "public selected direct API consumes original caller Color64 verbatim and produces entire independently literal native graph");
            const auto ink = depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 0x78) : Pixel{0x1201, 0x3403, 0x5605, 0x7807};
            check(
                d.composite(depth).pixel(17, 5) == ink &&
                    decode_cel(encode_cel(d)).composite(depth).same_pixels(d.composite(depth)),
                "selected direct Color64 remains distinct from Session's Pure projection and reopens to complete actual RGBA");
        }
}
void native_admission() {
    // 60D670 serial order proves+28 is flags1;552640 never tests marked+2C.
    for (unsigned owner : {0x22100000u, 0x24400000u, 0x21200000u, 0x20800000u})
        for (bool child : {false, true}) {
            const bool pure = owner == 0x21200000 || owner == 0x20800000;
            Document d(blank(64, owner, pure ? 0x21110001 : 0x21210001));
            (child ? d.data.active_plane()->common : d.data.layers[0].common).flags[1] = 0;
            const auto before = encode_cel(d.data);
            const auto r = apply_line_curve(d.data, draft(0), {16, 0, 0, pigment});
            check(!r.handled && !r.performed && !r.error.empty() && encode_cel(d.data) == before,
                  "native owner and child+28 zero individually reject direct vector publication atomically");
            bool denied{};
            try {
                LineCurveToolSession s(d, VectorLineCurveKind::Line, settings(0), pigment, false);
            } catch (const std::invalid_argument&) {
                denied = true;
            }
            check(denied && !d.can_undo() && encode_cel(d.data) == before,
                  "native visibility admission precedes public vector session capture");
        }
    for (bool child : {false, true}) {
        Document d(blank(64));
        LineCurveToolSession s(d, VectorLineCurveKind::Line, settings(0), pigment, false);
        s.begin_raw(draft(0).start);
        (child ? d.data.active_plane()->common : d.data.layers[0].common).flags[1] = 0;
        const auto before = encode_cel(d.data);
        const auto r = s.release_endpoint_raw(draft(0).end);
        check(r.stale && !r.performed && s.finished() && !d.can_undo() && encode_cel(d.data) == before,
              "owner or child becoming invisible after capture refuses stale vector publication");
    }
}
void pruned_noop() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x24400000u, 0x21200000u, 0x20800000u}) {
            Document d(blank(depth, owner, owner == 0x21200000 || owner == 0x20800000 ? 0x21110001 : 0x21210001));
            const auto before = encode_cel(d.data);
            LineCurveToolSession s(d, VectorLineCurveKind::Quadratic, settings(1), pigment, false);
            const auto r = draw(s, {VectorLineCurveKind::Quadratic, {128, 128}, {129, 129}, {130, 130}});
            check(
                r.handled && !r.performed && !r.cancelled && s.finished() && encode_cel(d.data) == before &&
                    !d.can_undo(),
                "fully pruned quadratic preserves original complete CEL and history under modern atomic no-op policy");
        }
}
void consumer_admission() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x24400000u, 0x21200000u, 0x20800000u}) {
            const bool pure = owner == 0x21200000 || owner == 0x20800000;
            auto initial = expected(blank(depth, owner, pure ? 0x21110001 : 0x21210001), 0,
                                    pure ? pigment | 0xffff000000000000ull : pigment);
            initial.layers[0].runtime_vector_high_water.fill(10);
            for (double x : {8388512., -8388640., 134217500., 536870912.}) {
                Document d(initial);
                d.commit(d.data, "existing");
                d.undo();
                const auto before = encode_cel(d.data);
                const auto image = d.data.composite(depth);
                const auto cursor = d.data.layers[0].runtime_vector_high_water;
                LineCurveRawDraft raw{VectorLineCurveKind::Line, {x, 128}, {}, {x + 128, 128}};
                const auto r = apply_line_curve(d.data, raw, {16, 0, 0, pigment});
                check(
                    !r.handled && !r.performed && !r.error.empty() && encode_cel(d.data) == before &&
                        d.data.layers[0].runtime_vector_high_water == cursor && !d.can_undo() && d.can_redo(),
                    "consumed raw-domain or actual normal2 fixed-point rejection preserves existing complete CEL, all runtime pool cursors and redo");
                LineCurveToolSession s(d, raw.kind, settings(0), pigment, false);
                const auto failed = draw(s, raw);
                check(
                    !failed.performed && !failed.error.empty() && s.finished() && encode_cel(d.data) == before &&
                        d.data.layers[0].runtime_vector_high_water == cursor && !d.can_undo() && d.can_redo() &&
                        d.data.composite(depth).same_pixels(image),
                    "public session refuses unrenderable far geometry atomically without losing prior pixels or history");
            }
            auto d = initial;
            const auto before = encode_cel(d);
            const LineCurveRawDraft extreme{
                VectorLineCurveKind::Line, {double(INT32_MAX), 128}, {}, {double(INT32_MAX), 128}};
            const auto r = apply_line_curve(d, extreme, {65536, 0, 0, pigment});
            check(
                !r.performed && !r.error.empty() && encode_cel(d) == before &&
                    d.layers[0].runtime_vector_high_water == initial.layers[0].runtime_vector_high_water,
                "signed32 edge and cache-inflation overflow inputs reject before persistent bounds or cursor publication");
            const auto width = apply_line_curve(d, draft(0), {std::numeric_limits<float>::max(), 0, 0, pigment});
            check(!width.performed && !width.error.empty() && encode_cel(d) == before,
                  "unbounded width cannot overflow generated saved stroke bounds");
            // Geometry close to the actual fixed-point limit remains accepted when
            // its inflated outline fits; off-page placement alone is not a rejection.
            const auto accepted = apply_line_curve(d, {VectorLineCurveKind::Line, {8388416, 128}, {}, {8388544, 128}},
                                                   {16, 0, 0, pigment});
            const auto reopened = decode_cel(encode_cel(d));
            const auto canonical = encode_cel(reopened);
            check(accepted.performed && !d.has_unrendered_content() &&
                      reopened.composite(depth).same_pixels(d.composite(depth)) &&
                      encode_cel(decode_cel(canonical)) == canonical,
                  "near-limit output preserves rendered pixels and stable canonical storage after reopen");
        }
}
void consumer_metadata() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x24400000u, 0x21200000u, 0x20800000u}) {
            const bool pure = owner == 0x21200000 || owner == 0x20800000;
            for (int variant = 0; variant < (pure ? 10 : 2); ++variant) {
                auto source = expected(blank(depth, owner, pure ? 0x21110001 : 0x21210001), 0,
                                       pure ? pigment | 0xffff000000000000ull : pigment);
                auto& l = source.layers[0];
                auto& p = l.planes[0];
                if (variant == 0)
                    l.common.opacity = 50;
                if (variant == 1)
                    l.common.opacity_mode = 4;
                if (variant == 2)
                    l.common.position[0].value = 1;
                if (variant == 3)
                    p.common.x = 1;
                if (variant == 4)
                    p.common.y = -1;
                if (variant == 5)
                    p.common.opacity = 50;
                if (variant == 6)
                    p.common.opacity_mode = 4;
                if (variant == 7)
                    p.common.position[1].value = 1;
                if (variant == 8)
                    p.common.position[0].unit = 4;
                if (variant == 9)
                    l.common.position[0].reference = std::numeric_limits<double>::infinity();
                l.runtime_vector_high_water.fill(10);
                Document d(source);
                d.commit(d.data, "existing");
                d.undo();
                const auto before = encode_cel(d.data);
                const auto r = apply_line_curve(d.data, draft(0), {16, 0, 0, pigment});
                check(
                    !r.performed && !r.error.empty() && encode_cel(d.data) == before &&
                        d.data.layers[0].runtime_vector_high_water == l.runtime_vector_high_water && !d.can_undo() &&
                        d.can_redo(),
                    "current Document metadata support boundary rejects atomically with complete raw source, runtime cursors and redo intact");
                bool denied{};
                try {
                    LineCurveToolSession s(d, VectorLineCurveKind::Line, settings(0), pigment, false);
                } catch (const std::invalid_argument&) {
                    denied = true;
                }
                check(
                    denied && encode_cel(d.data) == before && !d.can_undo() && d.can_redo(),
                    "unsupported consumer opacity or typed-position profile rejects before public vector snapshot publication");
            }
        }
}
DocumentData sparse_expected(DocumentData d) {
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.base.vertices.push_back({2, {128, 256, {1}}, {}});
    a.base.vertices.push_back({3, {256, 256, {1}}, {}});
    a.base.subcurves.push_back({1, {2, 3, 192, 256, 1, {}}, {}});
    VectorModelCurve m;
    m.subcurves = {1};
    m.flags = 3;
    m.line = 1;
    m.target_kinds = {0, 0};
    m.targets = {1, 1};
    m.crosspoints = {-1, -1};
    m.scalars = {128, 256, 257, 257, 112, 240, 273, 273};
    a.base.models.push_back({1, m, {}});
    VectorLine line;
    line.members = {{1, 1}};
    line.half_width_bits = 0x41800000;
    line.color = pigment | 0xffff000000000000ull;
    line.archived_bounds = {112, 240, 273, 273};
    a.base.lines.push_back({1, line, {}});
    a.base.high_water = {3, -1, 1, 1, -1, 1};
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0, 1};
    a.regions[0].value.holes = {0, 1};
    a.loops.push_back({1, {{{1, 1}, {1, 0}}, 0, {128, 256, 257, 257}, {}}, {}});
    a.face_high_water[0] = 1;
    Writer w;
    refs(w, {0, 1});
    w.u8(0xb3);
    l.planes[0].specific = w.data;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
void sparse_paint() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u})
            for (unsigned plane : {0x21110001u, 0x21120001u}) {
                auto initial = expected(blank(depth, owner, plane), 0, pigment | 0xffff000000000000ull);
                initial.base = make_document(8192, 4096, depth).base;
                initial.layers[0].common.width = 8192;
                initial.layers[0].common.height = 4096;
                Document d(initial);
                check(!d.data.has_unrendered_content(),
                      "existing short Line on large sparse Paint owner is actually supported before publication");
                const auto before = encode_cel(d.data);
                LineCurveToolSession s(d, VectorLineCurveKind::Line, settings(0), pigment, false);
                const auto r = draw(s, {VectorLineCurveKind::Line, {128, 256}, {}, {256, 256}});
                const auto wanted = encode_cel(sparse_expected(initial));
                check(
                    r.performed && r.dirty == Rect{7, 15, 11, 3} && r.document_damage == Rect{12, 12, 11, 3} &&
                        d.can_undo() && !d.data.has_unrendered_content(),
                    "actual sparse Paint executor admission permits large supported owners and one reversible append");
                check(
                    encode_cel(d.data) == wanted,
                    "entire independently authored sparse Paint CEL retains old LC and appends LC/MC/SC1, Vertex2/3, secondary Loop1 and original Region0");
                const auto image = d.data.composite(depth);
                const auto ink =
                    depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 255) : Pixel{0x1201, 0x3403, 0x5605, 65535};
                check(image.pixel(17, 5) == ink && image.pixel(17, 13) == ink && image.pixel(0, 0) == Pixel{},
                      "large sparse owner has actual exact old/new RGBA and transparent outside");
                auto reopen = decode_cel(wanted);
                check(reopen.composite(depth).same_pixels(image),
                      "large sparse persistent output reopens to the complete same RGBA");
                d.undo();
                check(retas_test::typed_equal(d.data, decode_cel(before)) && !d.can_undo() && d.can_redo(),
                      "sparse Paint output is one complete graph history item");
                d.redo();
                check(retas_test::typed_equal(d.data, linecurve_history_expected(decode_cel(wanted))),
                      "sparse Paint Redo restores all native pool and ownership fields");
                if (depth == 32 && owner == 0x21200000 && plane == 0x21110001) {
                    const auto path = std::filesystem::temp_directory_path() /
                                      ("retas-sparse-linecurve-" + std::to_string(getpid()) + ".cel");
                    d.save(path);
                    const auto saved = decode_cel(read_file(path));
                    std::filesystem::remove(path);
                    check(encode_cel(saved) == wanted && saved.composite(depth).same_pixels(image),
                          "actual sparse Paint disk save/reopen preserves complete CEL and RGBA");
                }
            }
}
constexpr std::uint64_t face_pigment = 0xffffbbbb77771111ull;
DocumentData face_source(int depth, unsigned owner) {
    auto d = blank(depth, owner, 0x21110001);
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.base.vertices = {
        {0, {32, 32, {0, 3}}, {}}, {1, {96, 32, {0, 1}}, {}}, {2, {96, 96, {1, 2}}, {}}, {3, {32, 96, {2, 3}}, {}}};
    a.base.subcurves = {{0, {0, 1, 64, 32, 0, {}}, {}},
                        {1, {1, 2, 96, 64, 1, {}}, {}},
                        {2, {2, 3, 64, 96, 2, {}}, {}},
                        {3, {3, 0, 32, 64, 3, {}}, {}}};
    const std::array<VectorBounds, 4> boxes{{{32, 32, 97, 33}, {96, 32, 97, 97}, {32, 96, 97, 97}, {32, 32, 33, 97}}};
    for (int id = 0; id < 4; ++id) {
        VectorModelCurve m;
        m.subcurves = {id};
        m.flags = 3;
        m.line = -1;
        m.crosspoints = {-1, -1};
        m.target_kinds = {0, 1};
        m.targets = {0, 1};
        auto b = boxes[id];
        m.scalars = {b.left, b.top, b.right, b.bottom, b.left, b.top, b.right, b.bottom};
        a.base.models.push_back({id, m, {}});
    }
    a.base.high_water = {3, -1, 3, 3, -1, -1};
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0, 1, 2, 3};
    a.border.regions = {0, 1};
    a.regions[0].value.holes = {0};
    a.regions.push_back({1, {{{{0, 1}, {1, 1}, {2, 1}, {3, 1}}, 1, {32, 32, 97, 97}, {}}, {}, {0}}, {}});
    a.loops = {{0, {{{3, 0}, {2, 0}, {1, 0}, {0, 0}}, 0, {32, 32, 97, 97}, {}}, {}}};
    a.faces = {{0, {1, 1, face_pigment, -1}, {}}};
    a.face_high_water = {0, 1, 0, -1, -1, -1};
    Plane p;
    p.family = 0x22100001;
    p.common = l.planes[0].common;
    Writer w;
    refs(w, {0});
    refs(w, {});
    refs(w, {});
    p.specific = w.data;
    l.planes.push_back(p);
    l.specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData face_append_expected(DocumentData d) {
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.base.vertices.push_back({4, {128, 128, {4}}, {}});
    a.base.vertices.push_back({5, {256, 128, {4}}, {}});
    a.base.subcurves.push_back({4, {4, 5, 192, 128, 4, {}}, {}});
    VectorModelCurve m;
    m.subcurves = {4};
    m.flags = 3;
    m.line = 0;
    m.target_kinds = {0, 0};
    m.targets = {1, 1};
    m.crosspoints = {-1, -1};
    m.scalars = {128, 128, 257, 129, 112, 112, 273, 145};
    a.base.models.push_back({4, m, {}});
    VectorLine line;
    line.members = {{4, 1}};
    line.half_width_bits = 0x41800000;
    line.color = pigment | 0xffff000000000000ull;
    line.archived_bounds = {112, 112, 273, 145};
    a.base.lines = {{0, line, {}}};
    a.base.high_water = {5, -1, 4, 4, -1, 0};
    a.border.vertices = {0, 1, 2, 3, 4, 5};
    a.border.models = {0, 1, 2, 3, 4};
    a.regions[0].value.holes = {0, 1};
    a.loops.push_back({1, {{{4, 1}, {4, 0}}, 0, {128, 128, 257, 129}, {}}, {}});
    a.face_high_water[0] = 1;
    Writer w;
    refs(w, {0});
    w.u8(0xb3);
    l.planes[0].specific = w.data;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData mixed_history_expected(DocumentData d) {
    if (d.layers[0].family == 0x21200000u) {
        auto a = decode_vector_paint_archive(d.layers[0]);
        // ROI L96 keeps MC0/3 and Vert0/1/3; active body-copy appends MC1/2
        // and their newly restored Vert2 before the new Line's MC4/Vert4/5.
        a.border.models = a.base.lines.empty() ? std::vector<int>{0, 3, 1, 2} : std::vector<int>{0, 3, 1, 2, 4};
        a.border.vertices = a.base.lines.empty() ? std::vector<int>{0, 1, 3, 2} : std::vector<int>{0, 1, 3, 2, 4, 5};
        d.layers[0].specific = encode_vector_paint_archive(a);
    }
    return d;
}
void mixed_faces() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u}) {
            const auto initial = face_source(depth, owner);
            Document d(initial);
            check(!d.data.has_unrendered_content(),
                  "independent reciprocal existing Paint Face source is actually renderable");
            const auto before = encode_cel(d.data);
            LineCurveToolSession s(d, VectorLineCurveKind::Line, settings(0), pigment, false);
            const auto r = draw(s, draft(0));
            const auto wanted = encode_cel(face_append_expected(initial));
            check(
                r.performed && !d.data.has_unrendered_content() && encode_cel(d.data) == wanted,
                "actual mixed Paint admission preserves complete existing Face graph/material and appends the independently literal Line graph");
            const auto image = d.data.composite(depth);
            const auto face = depth == 32 ? Pixel::rgba8(0x11, 0x77, 0xbb, 255) : Pixel{0x1111, 0x7777, 0xbbbb, 65535};
            const auto line = depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 255) : Pixel{0x1201, 0x3403, 0x5605, 65535};
            check(image.pixel(9, 1) == face && image.pixel(17, 5) == line && image.pixel(0, 0) == Pixel{},
                  "existing Face and new Line have exact independent actual RGBA through the joint Paint consumer");
            check(decode_cel(wanted).composite(depth).same_pixels(image),
                  "mixed Line/Face full RGBA survives persistent replay");
            d.undo();
            check(retas_test::typed_equal(d.data, mixed_history_expected(decode_cel(before))) && !d.can_undo(),
                  "mixed Paint publication restores every original Face/raw field in one Undo");
            d.redo();
            check(retas_test::typed_equal(d.data, mixed_history_expected(decode_cel(wanted))),
                  "mixed Paint Redo restores all ownership and materials");
        }
}
void selected_mixed_faces() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u}) {
            const auto initial = face_source(depth, owner);
            auto wanted = face_append_expected(initial);
            auto a = decode_vector_paint_archive(wanted.layers[0]);
            const auto cp_literal = decode_vector_line_archive(selected_line_expected(blank(depth), pigment).layers[0]);
            a.base.vertices[4].value.x = 160;
            a.base.vertices[5].value.x = 224;
            auto& model = a.base.models[4].value;
            model.flags = 0x33;
            model.crosspoints = {0, 1};
            model.scalars = {160, 128, 225, 129, 144, 112, 241, 145};
            a.base.crosspoints = cp_literal.crosspoints;
            a.base.high_water[4] = 1;
            a.base.lines[0].value.archived_bounds = {144, 112, 241, 145};
            a.loops[1].value.archived_bounds = {160, 128, 225, 129};
            wanted.layers[0].specific = encode_vector_paint_archive(a);
            Document d(initial);
            d.set_region_selection(rectangle_selection({10, 7, 4, 3}, {5, -3}));
            const auto before = encode_cel(d.data);
            const auto original_paint_child = d.data.layers[0].planes[1].specific;
            LineCurveToolSession s(d, VectorLineCurveKind::Line, settings(0), pigment, false);
            const auto r = draw(s, draft(0));
            check(
                r.performed && encode_cel(d.data) == encode_cel(wanted) &&
                    d.data.layers[0].planes[1].specific == original_paint_child && !d.data.has_unrendered_content(),
                "selected Pure conversion/rerun preserves an existing reciprocal material Face and its original actual Paint child in entire independent CEL");
            const auto image = d.data.composite(depth);
            check(
                image.same_pixels(wanted.composite(depth)) &&
                    image.pixel(9, 1) ==
                        (depth == 32 ? Pixel::rgba8(0x11, 0x77, 0xbb, 255) : Pixel{0x1111, 0x7777, 0xbbbb, 65535}) &&
                    image.pixel(17, 5).a == 65535 && image.pixel(14, 5).a == 0,
                "actual selected mixed Paint consumer retains independent Face material RGBA and selected native endpoint coverage");
            d.undo();
            check(retas_test::typed_equal(d.data, mixed_history_expected(decode_cel(before))) && !d.can_undo(),
                  "selected mixed Paint Undo restores every old Face/raw material and graph field");
            d.redo();
            check(retas_test::typed_equal(d.data, mixed_history_expected(wanted)) &&
                      decode_cel(encode_cel(d.data)).composite(depth).same_pixels(image),
                  "selected mixed Paint exact topology and complete RGBA survive Redo/reopen");
            if (depth == 64 && owner == 0x20800000) {
                const auto path = std::filesystem::temp_directory_path() /
                                  ("retas-selected-linecurve-" + std::to_string(getpid()) + ".cel");
                d.save(path);
                auto reopened = decode_cel(read_file(path));
                std::filesystem::remove(path);
                check(
                    retas_test::typed_equal(reopened, mixed_history_expected(wanted)) &&
                        reopened.composite(depth).same_pixels(image),
                    "selected actual mixed Paint disk save/reopen retains all material, CP and child ownership fields");
            }
        }
}
void selected_containing_face_boundary() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u}) {
            auto initial = face_source(depth, owner);
            auto& layer = initial.layers[0];
            auto a = decode_vector_paint_archive(layer);
            const std::array<std::array<int, 2>, 4> corners{{{0, 0}, {640, 0}, {640, 480}, {0, 480}}};
            for (int id = 0; id < 4; ++id) {
                auto& vertex = a.base.vertices[std::size_t(id)].value;
                vertex.x = corners[std::size_t(id)][0];
                vertex.y = corners[std::size_t(id)][1];
                auto& sc = a.base.subcurves[std::size_t(id)].value;
                const auto next = corners[std::size_t((id + 1) % 4)];
                sc.control_x = (vertex.x + next[0]) / 2;
                sc.control_y = (vertex.y + next[1]) / 2;
                auto& m = a.base.models[std::size_t(id)].value;
                const int left = std::min(vertex.x, next[0]), top = std::min(vertex.y, next[1]),
                          right = std::max(vertex.x, next[0]) + 1, bottom = std::max(vertex.y, next[1]) + 1;
                m.scalars = {left, top, right, bottom, left, top, right, bottom};
            }
            a.regions[1].value.outer.archived_bounds = {0, 0, 641, 481};
            a.loops[0].value.archived_bounds = {0, 0, 641, 481};
            layer.specific = encode_vector_paint_archive(a);
            check(!initial.has_unrendered_content(),
                  "independently authored containing material Face input is an actual supported consumer source");
            Document d(initial);
            d.set_region_selection(rectangle_selection({10, 7, 4, 3}, {5, -3}));
            d.commit(d.data, "old containing-face redo", HistorySelection::PreserveCurrent);
            d.undo();
            const auto before = encode_cel(d.data);
            const auto selection = d.region_selection;
            const auto cursor = d.data.layers[0].runtime_vector_high_water;
            const auto generation = d.state_generation(), selection_generation = d.region_selection_generation();
            LineCurveToolSession session(d, VectorLineCurveKind::Line, settings(0), pigment, false);
            const auto result = draw(session, draft(0));
            auto wanted = face_append_expected(initial);
            auto literal = decode_vector_paint_archive(wanted.layers[0]);
            const auto endpoints = decode_vector_line_archive(selected_line_expected(blank(depth), pigment).layers[0]);
            literal.base.vertices[4].value.x = 160;
            literal.base.vertices[5].value.x = 224;
            auto& mc = literal.base.models[4].value;
            mc.flags = 0x33;
            mc.crosspoints = {0, 1};
            mc.scalars = {160, 128, 225, 129, 144, 112, 241, 145};
            literal.base.crosspoints = endpoints.crosspoints;
            literal.base.high_water[4] = 1;
            literal.base.lines[0].value.archived_bounds = {144, 112, 241, 145};
            literal.loops[1].value.archived_bounds = {160, 128, 225, 129};
            literal.loops[1].value.region = 1;
            literal.regions[0].value.holes = {0};
            literal.regions[1].value.holes = {1};
            wanted.layers[0].specific = encode_vector_paint_archive(literal);
            const auto expected_wire = encode_cel(wanted);
            check(
                result.handled && result.performed && result.error.empty() && session.finished() &&
                    encode_cel(d.data) == expected_wire && d.can_undo() && !d.can_redo() &&
                    d.state_generation() == generation + 1 && d.region_selection_generation() == selection_generation &&
                    d.region_selection == selection,
                "selected containing Face publishes independently literal CP/SC/MC/LC pools and internal Loop ownership once, preserving selection and replacing old redo");
            const auto image = d.data.composite(depth);
            check(
                !d.data.has_unrendered_content() && image.same_pixels(wanted.composite(depth)) &&
                    encode_cel(initial) == before && decode_cel(expected_wire).composite(depth).same_pixels(image),
                "complete active Face with retained query rod reaches the public stored consumer and full CEL/RGBA replay without changing source");
            // Typed Paint replay keeps receiver H. Releasing vertices4 then5 and
            // CP0 then1 lowers the first-free cursor before the high slot, so H stays
            // 5/1. MC4, SC4, LC0 and Loop1 retire to3/3/-1/0; old Region/Face rebind.
            auto undo_cursor = cursor;
            if (owner == 0x21200000u)
                undo_cursor = {5, std::nullopt, 3, 3, 1, -1, 0, 1, 0, std::nullopt, std::nullopt, std::nullopt};
            d.undo();
            check(retas_test::typed_equal(d.data, decode_cel(before)) &&
                      d.data.layers[0].runtime_vector_high_water == undo_cursor && !d.can_undo() && d.can_redo(),
                  "one Undo restores original Face fields and native receiver allocator H");
            d.redo();
            check(retas_test::typed_equal(d.data, linecurve_history_expected(decode_cel(expected_wire))) &&
                      d.data.composite(depth).same_pixels(image),
                  "one Redo restores exact active Face internal rod and actual pixels");
            const auto packet = prepare_vector_line_selection(selection, initial.base.dpi, initial.base.dpi);
            auto direct_data = initial;
            const auto direct = apply_line_curve_selected(direct_data, draft(0), {16, 0, 0, pigment}, packet);
            literal.base.lines[0].value.color = pigment;
            wanted.layers[0].specific = encode_vector_paint_archive(literal);
            check(
                direct.handled && direct.performed && direct.error.empty() &&
                    encode_cel(direct_data) == encode_cel(wanted) && !direct_data.has_unrendered_content(),
                "direct selected API admits the same containing Face rod while retaining the caller's original Color64");
        }
}
void face_only_admission() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u})
            for (bool hidden : {false, true}) {
                auto d = face_source(depth, owner);
                auto& l = d.layers[0];
                l.planes[1].common.flags[1] = hidden ? 0 : 1;
                const auto before = encode_cel(d);
                auto archive = decode_vector_paint_archive(l);
                std::uint64_t storage = 2000, work = 3000;
                vector_tool_output_detail::admit_metadata(l);
                vector_tool_output_detail::admit_output(l, &archive, storage, work);
                check(
                    storage > 2000 && work > 3000 && encode_cel(d) == before &&
                        encode_vector_paint_archive(archive) == l.specific,
                    "Face-only solid admission retains complete persistent source and accumulates the actual consumer ledger, including hidden siblings");
                archive.faces[0].value.flags = 2;
                archive.faces[0].value.material = 0;
                archive.gradnodes = {{0, encode_vector_gradnode({0xffff000000000000ull, 0, {}}), {}},
                                     {1, encode_vector_gradnode({0xffff00000000ffffull, 0x3f800000, {}}), {}}};
                // The Face's local AA queries are finite, but the independent Face-only
                // consumer admits the complete32x24 owner gradient domain, which overflows
                // F32. The mixed Paint consumer has a different actual query contract.
                VectorArchiveGradation gradient;
                gradient.flags = 2;
                gradient.stops = {0, 1};
                gradient.faces = {0};
                gradient.end_x = 1;
                gradient.minor_ratio_bits = std::bit_cast<std::uint32_t>(1.0e-36f);
                archive.gradations = {{0, encode_vector_gradation(gradient), {}}};
                archive.face_high_water[3] = 1;
                archive.face_high_water[4] = 0;
                Writer lists;
                refs(lists, {0});
                refs(lists, {0});
                refs(lists, {});
                l.planes[1].specific = lists.data;
                l.specific = encode_vector_paint_archive(archive);
                const auto bad = encode_cel(d);
                storage = 2000;
                work = 3000;
                bool denied{};
                try {
                    vector_tool_output_detail::admit_output(l, &archive, storage, work);
                } catch (const std::invalid_argument&) {
                    denied = true;
                }
                check(
                    denied && d.has_unrendered_content() && encode_cel(d) == bad &&
                        encode_vector_paint_archive(archive) == l.specific,
                    "Face-only output uses its actual whole-context gradient gate instead of the permissive mixed Paint route and preserves complete candidate bytes");
                gradient.minor_ratio_bits = 0x3f800000;
                archive.gradations[0].value = encode_vector_gradation(gradient);
                l.specific = encode_vector_paint_archive(archive);
                storage = 2000;
                work = 3000;
                vector_tool_output_detail::admit_output(l, &archive, storage, work);
                check(
                    !d.has_unrendered_content() && storage > 2000 && work > 3000,
                    "finite Face-only gradient remains admitted through the actual independent consumer with cumulative costs");
                std::stop_source stop;
                stop.request_stop();
                const auto finite = encode_cel(d);
                const auto runtime = l.runtime_vector_high_water;
                storage = 2000;
                work = 3000;
                bool cancelled{};
                try {
                    vector_tool_output_detail::admit_output(l, &archive, storage, work, stop.get_token());
                } catch (const std::runtime_error&) {
                    cancelled = true;
                }
                check(
                    cancelled && storage == 2000 && work == 3000 && encode_cel(d) == finite &&
                        l.runtime_vector_high_water == runtime,
                    "shared Face-only cancellation precedes projection and preserves full source, runtime cursors and prior ledger");
            }
}
void fresh_temp_routes() {
    for (unsigned owner : {0x22100000u, 0x21200000u}) {
        auto initial = blank(32, owner, owner == 0x22100000u ? 0x21210001u : 0x21110001u);
        auto& l = initial.layers[0];
        l.common.resolution = .0001;
        l.common.x = 100;
        l.planes[0].common.resolution = numeric_detail::binary64(l.common.resolution * 16);
        if (owner == 0x21200000u) {
            auto a = decode_vector_paint_archive(l);
            a.border.common.resolution = l.planes[0].common.resolution;
            l.specific = encode_vector_paint_archive(a);
        }
        Document document(initial);
        if (owner == 0x22100000u)
            document.set_region_selection(rectangle_selection({0, 0, 32, 24}, {100, -3}));
        document.commit(document.data, "existing redo", HistorySelection::PreserveCurrent);
        document.undo();
        const auto before = encode_cel(document.data);
        LineCurveToolSession session(document, VectorLineCurveKind::Line, settings(0), pigment, false);
        const auto result = draw(session, draft(0));
        check(
            !result.performed && result.error.find("Fresh Temp origin") != std::string::npos &&
                encode_cel(document.data) == before && !document.can_undo() && document.can_redo(),
            "selected Vert and Pure reject overflowing document-DPI Temp origin before publication and preserve Redo");
    }
}
void capture_and_history() {
    auto big = blank(64);
    auto a = decode_vector_line_archive(big.layers[0]);
    a.layer_suffix.resize(8ull * 1024 * 1024);
    big.layers[0].specific = encode_vector_line_archive(a);
    const auto before = encode_cel(big);
    forbidden = big.layers[0].specific.size();
    bool owner_copy_failed = false;
    try {
        const auto result = apply_line_curve(big, draft(0), {16, 0, 0, pigment});
        owner_copy_failed = !result.performed && !result.error.empty();
    } catch (const std::bad_alloc&) {
        owner_copy_failed = true;
    }
    forbidden = 0;
    check(owner_copy_failed && encode_cel(big) == before,
          "allocation failure while copying an owner leaves its archive intact");
    Document large(big);
    forbidden = big.layers[0].specific.size();
    bool denied = false;
    try {
        LineCurveToolSession s(large, VectorLineCurveKind::Line, settings(0), pigment, false);
    } catch (const std::bad_alloc&) {
        denied = true;
    }
    forbidden = 0;
    check(denied && encode_cel(large.data) == before && !large.can_undo(),
          "failed session snapshot publishes no edits");
    LineCurveToolSession retry(large, VectorLineCurveKind::Line, settings(0), pigment, false);
    check(draw(retry, draft(0)).performed && large.can_undo(), "a large owner can be edited after allocation recovers");
    large.undo();
    const auto restored = decode_vector_line_archive(large.data.layers[0]);
    check(retas_test::typed_equal(large.data, big) && restored.layer_suffix == a.layer_suffix &&
              restored.lines.empty() && large.can_redo(),
          "undo restores the typed geometry and retains the owner suffix");
    auto old = blank(64);
    a = decode_vector_line_archive(old.layers[0]);
    a.layer_suffix.resize(2ull * 1024 * 1024);
    old.layers[0].specific = encode_vector_line_archive(a);
    const auto old_size = old.layers[0].specific.size();
    Document d(old);
    d.commit(d.data, "old vector revision");
    d.data = blank(64);
    const auto current = encode_cel(d.data);
    forbidden = old_size;
    LineCurveToolSession s(d, VectorLineCurveKind::Line, settings(0), pigment, false);
    const auto r = draw(s, draft(0));
    forbidden = 0;
    check(r.performed && d.can_undo(),
          "actual vector publication uses transact without cloning existing large Revision");
    d.undo();
    check(retas_test::typed_equal(d.data, decode_cel(current)) && d.can_undo(),
          "new history restores current input and retains prior history");
    auto source = blank(64);
    a = decode_vector_line_archive(source.layers[0]);
    a.layer_suffix.resize(5003);
    source.layers[0].specific = encode_vector_line_archive(a);
    Document late(source);
    late.commit(late.data, "existing");
    late.undo();
    const auto input = encode_cel(late.data);
    LineCurveToolSession pending(late, VectorLineCurveKind::Line, settings(0), pigment, false);
    pending.begin_raw(draft(0).start);
    std::stop_source stop;
    watched = source.layers[0].specific.size();
    copies = 0;
    stop_copy = 3;
    allocation_stop = &stop;
    const auto interrupted = pending.release_endpoint_raw(draft(0).end, stop.get_token());
    watched = stop_copy = 0;
    allocation_stop = nullptr;
    check(
        stop.stop_requested() && copies == 3 && interrupted.cancelled && !interrupted.performed &&
            encode_cel(late.data) == input && !late.can_undo() && late.can_redo(),
        "stop during transaction rollback snapshot allocation rejects before moving prepared vector graph or altering old redo");
}
}  // namespace
void* operator new(std::size_t n) {
    if (forbidden && n == forbidden)
        throw std::bad_alloc();
    if (watched && n == watched) {
        ++copies;
        if (copies == stop_copy && allocation_stop)
            allocation_stop->request_stop();
    }
    if (auto* p = std::malloc(n ? n : 1))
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
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        matrix();
        alpha_zero_and_nudge();
        weighted_profiles();
        errors_and_stale();
        native_admission();
        pruned_noop();
        consumer_admission();
        consumer_metadata();
        sparse_paint();
        mixed_faces();
        face_only_admission();
        capture_and_history();
        selected_rectangle();
        selected_whole();
        selected_atomic();
        selected_active_child();
        selected_mask_holes();
        selected_pure();
        selected_pure_active_child();
        selected_mixed_faces();
        selected_direct();
        selected_containing_face_boundary();
        fresh_temp_routes();
        std::cout << "PASS " << checks << " vector LINE/CURV tool contracts\n";
        return 0;
    } catch (const std::exception& e) {
        forbidden = watched = 0;
        allocation_stop = nullptr;
        std::cerr << "after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
