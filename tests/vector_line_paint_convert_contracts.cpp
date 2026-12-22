#include "../src/vector/edit/vector_line_paint_convert.hpp"
#include "../src/vector/geometry/vector_mask_region.hpp"
#include "retas/vector_color_metadata.hpp"
#include <iostream>

namespace {
using namespace retas;
using namespace retas::vector_graph_detail;
int checks{};
void check(bool condition, const char* reason) {
    ++checks;
    if (!condition)
        throw std::runtime_error(reason);
}
void refs(Writer& w, const std::vector<int>& values) {
    w.i32(int(values.size()));
    for (int id : values)
        w.i32(id);
}
bool members(const std::vector<VectorLineMember>& actual, const std::vector<VectorLineMember>& expected) {
    return std::ranges::equal(actual, expected,
                              [](auto a, auto b) { return a.model == b.model && a.selector == b.selector; });
}
struct Scene {
    DocumentData document;
    VectorPaintArchive archive;
};
Scene destination(int depth) {
    Scene s;
    s.document = make_document(64, 48, depth);
    auto& owner = s.document.layers[0];
    owner.family = 0x21200000;
    owner.planes.clear();
    s.archive.base.high_water.fill(-1);
    s.archive.face_high_water.fill(-1);
    s.archive.border.common = owner.common;
    s.archive.border.common.resolution *= 16;
    s.archive.border.common.width = s.archive.border.common.height = s.archive.border.common.depth = 0;
    Plane paint, line;
    paint.family = 0x22100001;
    paint.common = s.archive.border.common;
    Writer p;
    p.i32(0);
    p.i32(0);
    p.i32(0);
    paint.specific = p.data;
    line.family = 0x21110001;
    line.common = paint.common;
    Writer l;
    l.i32(0);
    line.specific = l.data;
    owner.planes = {paint, line};
    owner.current_plane = 0;
    s.archive.regions.push_back({0, {{{}, 0, {}, {}}, {}, {}}, {}});
    s.archive.border.regions = {0};
    s.archive.face_high_water[1] = 0;
    owner.specific = encode_vector_paint_archive(s.archive);
    return s;
}
struct Source {
    DocumentData document;
    VectorLineArchive archive;
    std::vector<int> lines;
};
Source source(int depth, unsigned family = 0x22100000, unsigned plane_family = 0x21210001, int sparse = 0,
              bool reverse = false) {
    Source s;
    s.document = make_document(64, 48, depth);
    auto& owner = s.document.layers[0];
    owner.family = family;
    owner.planes.clear();
    s.archive.high_water.fill(-1);
    const std::array<VectorFaceVertex, 4> points{{{160, 160}, {320, 160}, {320, 320}, {160, 320}}};
    const int line = sparse + 11;
    VectorLine lc;
    lc.half_width_bits = 0x41800000;
    lc.color = 0xffff00000000ffffull;
    for (int i = 0; i < 4; ++i) {
        const int vertex = sparse + 2 * i, sub = sparse + 3 * i, model = sparse + 5 * i;
        const int next = sparse + 2 * ((i + 1) % 4);
        const auto a = points[std::size_t(i)], b = points[std::size_t((i + 1) % 4)];
        s.archive.vertices.push_back({vertex, {a.x, a.y, {sparse + 3 * ((i + 3) % 4), sub}}, {0xa0}});
        s.archive.subcurves.push_back({sub, {vertex, next, (a.x + b.x) / 2, (a.y + b.y) / 2, model, {}}, {0xb0}});
        VectorModelCurve m;
        m.subcurves = {sub};
        m.flags = 3;
        m.line = line;
        m.targets = {-1, -1};
        m.crosspoints = {-1, -1};
        m.scalars = {std::min(a.x, b.x),      std::min(a.y, b.y),      std::max(a.x, b.x) + 1,
                     std::max(a.y, b.y) + 1,  std::min(a.x, b.x) - 16, std::min(a.y, b.y) - 16,
                     std::max(a.x, b.x) + 17, std::max(a.y, b.y) + 17};
        s.archive.models.push_back({model, m, {0xc0}});
        lc.members.push_back({model, 1});
    }
    if (reverse) {
        std::ranges::reverse(lc.members);
        for (auto& member : lc.members)
            member.selector = 0;
    }
    lc.archived_bounds = {144, 144, 337, 337};
    s.archive.lines.push_back({line, lc, {0xd0}});
    s.lines = {line};
    s.archive.high_water = {sparse + 6, -1, sparse + 9, sparse + 15, -1, line};
    Plane plane;
    plane.family = plane_family;
    plane.common = owner.common;
    plane.common.width = plane.common.height = plane.common.depth = 0;
    plane.common.resolution *= 16;
    Writer top, lines, envelope;
    std::vector<int> vertices, models;
    for (const auto& v : s.archive.vertices)
        vertices.push_back(v.index);
    for (const auto& m : s.archive.models)
        models.push_back(m.index);
    refs(top, vertices);
    refs(top, models);
    refs(lines, s.lines);
    envelope.section(top.data);
    envelope.section(lines.data);
    plane.specific = envelope.data;
    owner.planes = {plane};
    owner.current_plane = 0;
    owner.specific = encode_vector_line_archive(s.archive);
    return s;
}
std::uint64_t references(const Scene& s) {
    const auto& a = s.archive;
    std::uint64_t n = a.border.vertices.size() + a.border.models.size() + a.border.regions.size();
    for (const auto& v : a.base.vertices)
        n += v.value.subcurves.size();
    for (const auto& m : a.base.models) {
        n += m.value.subcurves.size();
        for (int id : m.value.crosspoints)
            n += id >= 0;
    }
    for (const auto& sc : a.base.subcurves)
        n += sc.value.scales.size();
    for (const auto& line : a.base.lines)
        n += line.value.members.size() + 1;
    for (const auto& r : a.regions)
        n += r.value.outer.members.size() + r.value.holes.size() + r.value.faces.size();
    for (const auto& loop : a.loops)
        n += loop.value.members.size();
    for (const auto& p : s.document.layers[0].planes)
        if (p.family == 0x22100001 || p.family == 0x22100002) {
            vector_material_detail::PaintLists lists(p);
            for (const auto& ids : lists.ids)
                n += ids.size();
        }
    return n;
}
vector_line_paint_detail::ConversionResult apply(Scene& s, const Source& src, bool single = false, bool rerun = true,
                                                 std::stop_token stop = {}, int limit = 0, std::size_t source_plane = 0,
                                                 std::array<std::int32_t, 2> translation = {}) {
    auto candidate = s;
    auto& a = candidate.archive;
    auto& owner = candidate.document.layers[0];
    std::uint64_t wire = owner.specific.size(),
                  nodes = a.base.vertices.size() + a.base.subcurves.size() + a.base.models.size() +
                          a.base.lines.size() + a.regions.size() + a.loops.size() + a.faces.size(),
                  reference_count = references(candidate), storage{}, work{};
    Editor e(a.base, &a, owner, BorderOwnerTag{}, wire, nodes, reference_count, storage, work, stop);
    vector_boundary_detail::Integrator target(e);
    vector_line_paint_detail::ConversionSettings settings;
    settings.planes = {{source_plane, 1}};
    settings.translation = translation;
    if (limit == 1)
        nodes = UINT64_MAX;
    if (limit == 2)
        reference_count = UINT64_MAX;
    if (limit == 3)
        wire = std::uint64_t(UINT32_MAX);
    if (limit == 4)
        storage = std::uint64_t(PTRDIFF_MAX);
    if (limit == 5)
        work = UINT64_MAX;
    auto result = single ? vector_line_paint_detail::convert_line(target, src.archive, src.document.layers[0],
                                                                  src.lines.front(), settings, rerun)
                         : vector_line_paint_detail::convert_lines(target, src.archive, src.document.layers[0],
                                                                   src.lines, settings);
    owner.specific = encode_vector_paint_archive(a);
    s = std::move(candidate);
    return result;
}
Scene expected_rectangle(int depth) {
    // Independent directed clone/closure-weld/5C3DD0/5C2410 literals. The
    // first copied endpoint0 is welded to4; fresh exterior1 is retired.
    // Zero-width endpoint fans have both corner kinds0: no CP is allocated.
    // OnlySC0 changes endpoint identity; its incremental cache adds1 support.
    auto s = destination(depth);
    auto& a = s.archive;
    a.base.vertices = {{1, {320, 160, {0, 1}}, {}},
                       {2, {320, 320, {1, 2}}, {}},
                       {3, {160, 320, {2, 3}}, {}},
                       {4, {160, 160, {3, 0}}, {}}};
    a.base.subcurves = {{0, {4, 1, 240, 160, 0, {}}, {}},
                        {1, {1, 2, 320, 240, 1, {}}, {}},
                        {2, {2, 3, 240, 320, 2, {}}, {}},
                        {3, {3, 4, 160, 240, 3, {}}, {}}};
    const std::array<std::array<int, 8>, 4> boxes{{{160, 160, 321, 161, 159, 159, 322, 162},
                                                   {320, 160, 321, 321, 320, 160, 321, 321},
                                                   {160, 320, 321, 321, 160, 320, 321, 321},
                                                   {160, 160, 161, 321, 160, 160, 161, 321}}};
    for (int i = 0; i < 4; ++i) {
        VectorModelCurve m;
        m.subcurves = {i};
        m.flags = 3;
        m.line = 0;
        m.target_kinds = {0, 1};
        m.targets = {0, 2};
        m.scalars = boxes[std::size_t(i)];
        m.crosspoints = {-1, -1};
        a.base.models.push_back({i, m, {}});
    }
    VectorLine lc;
    lc.members = {{0, 1}, {1, 1}, {2, 1}, {3, 1}};
    lc.color = 0xffff00000000ffffull;
    lc.half_width_bits = 0;
    lc.archived_bounds = {160, 160, 321, 321};
    a.base.lines = {{0, lc, {}}};
    a.base.high_water = {4, -1, 3, 3, -1, 0};
    a.face_high_water = {0, 2, -1, -1, -1, -1};
    a.border.vertices = {1, 2, 3, 4};
    a.border.models = {0, 1, 2, 3};
    a.border.regions = {0, 2};
    a.regions[0].value.holes = {0};
    a.regions.push_back({2, {{{{0, 1}, {1, 1}, {2, 1}, {3, 1}}, 2, {160, 160, 321, 321}, {}}, {}, {}}, {}});
    a.loops = {{0, {{{0, 0}, {3, 0}, {2, 0}, {1, 0}}, 0, {160, 160, 321, 321}, {}}, {}}};
    Writer line;
    refs(line, {0});
    s.document.layers[0].planes[1].specific = line.data;
    s.document.layers[0].specific = encode_vector_paint_archive(a);
    return s;
}
Scene containing_target(int depth) {
    auto s = destination(depth);
    auto& a = s.archive;
    const std::array<VectorFaceVertex, 4> points{{{0, 0}, {640, 0}, {640, 480}, {0, 480}}};
    for (int i = 0; i < 4; ++i) {
        const auto first = points[std::size_t(i)], end = points[std::size_t((i + 1) % 4)];
        a.base.vertices.push_back({i, {first.x, first.y, {(i + 3) % 4, i}}, {}});
        a.base.subcurves.push_back({i, {i, (i + 1) % 4, (first.x + end.x) / 2, (first.y + end.y) / 2, i, {}}, {}});
        VectorModelCurve m;
        m.subcurves = {i};
        m.flags = 3;
        m.line = -1;
        m.targets = {0, 1};
        m.target_kinds = {0, 1};
        m.crosspoints = {-1, -1};
        m.scalars = {std::min(first.x, end.x),
                     std::min(first.y, end.y),
                     std::max(first.x, end.x) + 1,
                     std::max(first.y, end.y) + 1,
                     0,
                     0,
                     0,
                     0};
        a.base.models.push_back({i, m, {}});
    }
    a.base.high_water = {3, -1, 3, 3, -1, -1};
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0, 1, 2, 3};
    a.border.regions = {0, 1};
    a.regions[0].value.holes = {0};
    a.regions.push_back({1, {{{{0, 1}, {1, 1}, {2, 1}, {3, 1}}, 1, {0, 0, 641, 481}, {}}, {}, {0}}, {}});
    a.loops = {{0, {{{0, 0}, {3, 0}, {2, 0}, {1, 0}}, 0, {0, 0, 641, 481}, {}}, {}}};
    a.faces = {{0, {1, 1, 0xffffffff00000000ull, -1}, {}}};
    a.face_high_water = {0, 1, 0, -1, -1, -1};
    Writer paint;
    refs(paint, {0});
    refs(paint, {});
    refs(paint, {});
    s.document.layers[0].planes[0].specific = paint.data;
    s.document.layers[0].specific = encode_vector_paint_archive(a);
    return s;
}
void ordinary() {
    for (int depth : {32, 64})
        for (unsigned family : {0x22100000u, 0x24400000u})
            for (unsigned plane : {0x21210001u, 0x21220001u}) {
                auto s = destination(depth);
                const auto src = source(depth, family, plane, 4096);
                const auto input = encode_cel(src.document), before = encode_cel(s.document);
                const auto result = apply(s, src);
                check(result.line_occurrences == std::vector<int>{0} &&
                          vector_line_plane_references(s.document.layers[0].planes[1]) == std::vector<int>{0},
                      "Line-to-Paint retains the real fresh LC rather than releasing a sampler temporary");
                check(s.archive.base.lines.size() == 1 &&
                          s.archive.base.lines[0].value.color == 0xffff00000000ffffull &&
                          s.archive.base.lines[0].value.half_width_bits == 0x41800000,
                      "retained LC preserves exact Color64 and width through actual typed source clone");
                check(
                    s.archive.base.vertices.size() == 4 && s.archive.base.subcurves.size() == 4 &&
                        s.archive.base.models.size() == 4 && s.archive.faces.empty(),
                    "real closing endpoint normalization produces a four-edge Region graph without manufacturing source Paint Faces");
                check(s.archive.border.regions == std::vector<int>{0, 2} &&
                          members(s.archive.regions[1].value.outer.members, {{0, 1}, {1, 1}, {2, 1}, {3, 1}}),
                      "ordinary directed input emits native positive membership and retires its fresh exterior");
                check(s.archive.loops.size() == 1 && s.archive.loops[0].value.region == 0 &&
                          members(s.archive.loops[0].value.members, {{0, 0}, {3, 0}, {2, 0}, {1, 0}}),
                      "negative contour is installed as the target exterior hole with original native discovery order");
                check(result.affected.models.empty() && result.affected.regions == std::vector<int>{0} &&
                          result.context_dirty == VectorBounds{144, 144, 337, 337},
                      "pre-copy cached width bbox selects target exterior and controls converter dirty");
                const auto output = encode_cel(s.document);
                const auto reopened = decode_cel(output);
                check(encode_cel(reopened) == output && encode_cel(src.document) == input,
                      "real target CEL reopens byte exactly while source sparse ownership remains immutable");
                const auto image = reopened.composite(depth);
                check(image.pixel(10, 15) == Pixel::rgba8(255, 0, 0) && image.pixel(15, 15).a == 0 &&
                          image.pixel(25, 15).a == 0,
                      "actual mixed Paint/Line RGBA renders the retained line and transparent unpainted Region");
                Document d(decode_cel(before));
                d.commit(d.data, "Convert line to Paint", HistorySelection::PreserveCurrent);
                d.data = s.document;
                d.undo();
                check(encode_cel(d.data) == before,
                      "actual Document Undo restores target before directed Line conversion");
                d.redo();
                check(encode_cel(d.data) == output,
                      "actual Document Redo restores Line memberships and Region topology");
            }
}
void literal_zero_width() {
    for (int depth : {32, 64}) {
        auto s = destination(depth);
        auto src = source(depth);
        src.archive.lines[0].value.half_width_bits = 0;
        src.archive.lines[0].value.archived_bounds = {160, 160, 321, 321};
        src.document.layers[0].specific = encode_vector_line_archive(src.archive);
        const auto r = apply(s, src);
        check(
            encode_cel(s.document) == encode_cel(expected_rectangle(depth).document),
            "complete zero-width target CEL matches independent endpoint-weld, twelve pools, retained LC and Region allocation literals");
        check(r.context_dirty == VectorBounds{160, 160, 321, 321},
              "zero-width converter dirty consumes original frozen LC bbox");
    }
}
void empty_and_duplicate() {
    for (int depth : {32, 64}) {
        auto src = source(depth);
        src.archive.lines[0].value.members.clear();
        src.archive.lines[0].value.archived_bounds = {};
        src.archive.vertices.clear();
        src.archive.subcurves.clear();
        src.archive.models.clear();
        src.archive.high_water = {-1, -1, -1, -1, -1, 11};
        Writer top, lc, plane;
        refs(top, {});
        refs(top, {});
        refs(lc, {11});
        plane.section(top.data);
        plane.section(lc.data);
        src.document.layers[0].planes[0].specific = plane.data;
        src.document.layers[0].specific = encode_vector_line_archive(src.archive);
        auto s = destination(depth);
        const auto before = encode_cel(s.document);
        const auto empty = apply(s, src, true);
        check(empty.line_occurrences.empty() && empty.new_regions.empty() && empty.affected.regions.empty() &&
                  encode_cel(s.document) == before,
              "single native5D52B0 empty source LC returns before query, allocation and Region conversion");
        const auto array = apply(s, src);
        check(array.line_occurrences == std::vector<int>{0} && s.archive.base.lines.size() == 1 &&
                  s.archive.base.lines[0].value.members.empty() && s.archive.border.regions == std::vector<int>{0},
              "array5D4F10 empty LC still clones and groups before exterior merge");
        check(encode_cel(decode_cel(encode_cel(s.document))) == encode_cel(s.document),
              "empty cloned LC and actual pure Line owner survive CEL reopen");
        src = source(depth);
        src.lines.push_back(src.lines.front());
        src.archive.lines[0].value.half_width_bits = 0;
        src.archive.lines[0].value.archived_bounds = {160, 160, 321, 321};
        src.document.layers[0].specific = encode_vector_line_archive(src.archive);
        s = destination(depth);
        const auto input = encode_cel(src.document);
        const auto result = apply(s, src);
        check(result.line_occurrences == std::vector<int>{0, 1} && s.archive.base.lines.size() == 1 &&
                  s.archive.base.lines[0].index == 1 &&
                  vector_line_plane_references(s.document.layers[0].planes[1]) == std::vector<int>{1},
              "native LC pointer array retains released singleton0 while actual owner retains representativeLC1");
        check(
            s.archive.base.models.size() == 4 && s.archive.base.subcurves.size() == 4 &&
                s.archive.regions.size() == 2 && s.archive.loops.size() == 1 && s.archive.faces.empty(),
            "complete duplicate source occurrences converge through real classified detach and target Region integration");
        check(
            encode_cel(decode_cel(encode_cel(s.document))) == encode_cel(s.document) &&
                encode_cel(src.document) == input,
            "released LC occurrence is consumed through its cleared member head while live target CEL remains valid and source immutable");
    }
}
void atomic_rejections() {
    for (int limit = 1; limit <= 8; ++limit) {
        auto s = destination(32);
        auto src = source(32);
        std::stop_source stop;
        if (limit == 6)
            stop.request_stop();
        if (limit == 7)
            src.archive.vertices[0].value.x = INT32_MAX;
        if (limit == 8)
            src.document.layers[0].planes[0].family = 0x21210002;
        src.document.layers[0].specific = encode_vector_line_archive(src.archive);
        const auto before = encode_cel(s.document), input = encode_cel(src.document);
        bool rejected{};
        try {
            apply(s, src, false, true, stop.get_token(), limit);
        } catch (const std::exception&) {
            rejected = true;
        }
        check(
            rejected && encode_cel(s.document) == before && encode_cel(src.document) == input,
            "converter budget/cancel/raw-domain/wrong-child failure discards the entire candidate and preserves immutable source");
    }
    auto s = destination(32);
    s.archive.base.lines.push_back({1, {}, {}});
    s.archive.base.high_water[5] = 1;
    Writer owner;
    refs(owner, {1});
    s.document.layers[0].planes[1].specific = owner.data;
    s.document.layers[0].specific = encode_vector_paint_archive(s.archive);
    auto src = source(32);
    src.lines.push_back(src.lines.front());
    const auto before = encode_cel(s.document);
    bool rejected{};
    try {
        apply(s, src);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(
        rejected && encode_cel(s.document) == before,
        "actual cloned LC slots0/2 reject the unrecovered72-byte stride domain without imposing sparse source identity restrictions");
}
void contained_material() {
    for (int depth : {32, 64})
        for (bool single : {false, true})
            for (bool rerun : {false, true}) {
                auto s = containing_target(depth);
                const auto src = source(depth);
                const auto before = encode_cel(s.document), input = encode_cel(src.document);
                const auto result = apply(s, src, single, rerun);
                check(
                    result.affected.models.empty() && result.affected.regions == std::vector<int>{1} &&
                        result.context_dirty == VectorBounds{0, 0, 641, 481},
                    "contained native target pass inherits saved outer dirty while original LC saved box supplies the pre-copy query");
                check(
                    s.archive.base.lines.size() == 1 && s.archive.base.lines[0].value.color == 0xffff00000000ffffull &&
                        s.archive.faces.size() == 2 && s.archive.faces[1].value.color == 0xffffffff00000000ull,
                    "real Line-to-Paint Region integration clones existing target material and preserves the independent Line color");
                check(
                    s.archive.border.regions == std::vector<int>{0, 1, 3} &&
                        s.archive.regions[1].value.holes == std::vector<int>{1} &&
                        s.archive.regions[2].value.faces == std::vector<int>{1} && s.archive.loops[1].value.region == 1,
                    "contained inverse hole splices to the old container, fresh exterior is retired and new positive Face remains bound");
                const auto output = encode_cel(s.document);
                const auto reopened = decode_cel(output);
                check(encode_cel(reopened) == output && encode_cel(src.document) == input,
                      "material inheritance and actual Line owner persist through CEL reopen without changing source");
                const auto image = reopened.composite(depth);
                check(
                    image.pixel(10, 15) == Pixel::rgba8(255, 0, 0) && image.pixel(15, 15) == Pixel::rgba8(0, 0, 255) &&
                        image.pixel(30, 15) == Pixel::rgba8(0, 0, 255) && image.pixel(45, 15).a == 0,
                    "actual target RGBA consumes inherited Face inside/outside the cut and retained red Line at the boundary");
                Document document(decode_cel(before));
                document.commit(document.data, "Line conversion", HistorySelection::PreserveCurrent);
                document.data = s.document;
                document.undo();
                check(encode_cel(document.data) == before,
                      "material and geometry conversion Undo restores original containing target");
                document.redo();
                check(encode_cel(document.data) == output,
                      "material and geometry conversion Redo restores full cloned Line and Face graph");
            }
}
void target_intersections() {
    for (int depth : {32, 64}) {
        auto s = containing_target(depth);
        auto src = source(depth);
        for (auto& v : src.archive.vertices)
            v.value.x = 2 * v.value.x + 160;
        for (auto& sc : src.archive.subcurves)
            sc.value.control_x = 2 * sc.value.control_x + 160;
        src.archive.lines[0].value.archived_bounds = {464, 144, 817, 337};
        src.document.layers[0].specific = encode_vector_line_archive(src.archive);
        const auto before = encode_cel(s.document), input = encode_cel(src.document);
        const auto result = apply(s, src);
        check(
            result.affected.models == std::vector<int>{1} && result.affected.regions == std::vector<int>{0, 1},
            "frozen source LC box queries original target right edge and both side Regions before copied geometry exists");
        check(
            s.archive.base.lines.size() == 1 && s.archive.base.lines[0].value.members.size() == 6 &&
                s.archive.base.subcurves.size() == 12,
            "real target interaction splits both copied horizontal lines and the old crossing boundary without dropping LC membership");
        const auto output = encode_cel(s.document);
        const auto reopened = decode_cel(output);
        check(encode_cel(reopened) == output && encode_cel(src.document) == input,
              "target intersection MC/SC/Region graph saves and reopens with immutable source");
        const auto image = reopened.composite(depth);
        check(
            image.pixel(30, 15) == Pixel::rgba8(255, 0, 0) && image.pixel(35, 15) == Pixel::rgba8(0, 0, 255) &&
                image.pixel(45, 15).a == 0 && image.pixel(50, 15) == Pixel::rgba8(255, 0, 0) &&
                image.pixel(20, 15) == Pixel::rgba8(0, 0, 255),
            "actual RGBA retains source Line across the old Face boundary while inheriting material only in original target coverage");
        Document document(decode_cel(before));
        document.commit(document.data, "Intersecting line conversion", HistorySelection::PreserveCurrent);
        document.data = s.document;
        document.undo();
        check(encode_cel(document.data) == before,
              "target interaction Undo restores original unsplit geometry and Face");
        document.redo();
        check(encode_cel(document.data) == output, "target interaction Redo restores full split Line and Region graph");
    }
}
Source aliased_source(int depth) {
    auto src = source(depth), right = source(depth, 0x22100000, 0x21210001, 100);
    for (auto& v : right.archive.vertices)
        v.value.x += 160;
    for (auto& sc : right.archive.subcurves)
        sc.value.control_x += 160;
    right.archive.lines[0].value.archived_bounds = {304, 144, 497, 337};
    src.archive.vertices.insert(src.archive.vertices.end(), right.archive.vertices.begin(),
                                right.archive.vertices.end());
    src.archive.subcurves.insert(src.archive.subcurves.end(), right.archive.subcurves.begin(),
                                 right.archive.subcurves.end());
    src.archive.models.insert(src.archive.models.end(), right.archive.models.begin(), right.archive.models.end());
    src.archive.lines.insert(src.archive.lines.end(), right.archive.lines.begin(), right.archive.lines.end());
    src.archive.high_water = {106, -1, 109, 115, -1, 111};
    Writer top, lc, plane;
    std::vector<int> vertices, models;
    for (const auto& v : src.archive.vertices)
        vertices.push_back(v.index);
    for (const auto& m : src.archive.models)
        models.push_back(m.index);
    refs(top, vertices);
    refs(top, models);
    refs(lc, {11, 111});
    plane.section(top.data);
    plane.section(lc.data);
    src.document.layers[0].planes[0].specific = plane.data;
    src.document.layers[0].specific = encode_vector_line_archive(src.archive);
    src.lines = {11, 11, 111};
    return src;
}
void retained_alias() {
    for (int depth : {32, 64}) {
        auto src = aliased_source(depth);
        auto s = containing_target(depth);
        const auto before = encode_cel(s.document), input = encode_cel(src.document);
        const auto result = apply(s, src);
        check(
            result.line_occurrences == std::vector<int>{0, 1, 2, 0} &&
                vector_line_plane_references(s.document.layers[0].planes[1]) == std::vector<int>{0, 1, 2},
            "native original LC0 pointer aliases its reused suffix and remains duplicated at the temporary array tail");
        check(
            s.archive.base.lines.size() == 3 &&
                members(record(s.archive.base.lines, 0).value.members, {{10, 1}, {11, 1}}) &&
                members(record(s.archive.base.lines, 1).value.members, {{8, 1}}) &&
                members(record(s.archive.base.lines, 2).value.members, {{12, 1}, {13, 1}, {14, 1}, {15, 1}}),
            "real classified detach preserves head, new insert-before suffix and right shared-edge LC membership literals");
        const auto output = encode_cel(s.document);
        const auto reopened = decode_cel(output);
        check(
            encode_cel(reopened) == output && encode_cel(src.document) == input,
            "same-slot repeated native array consumption retains a valid actual target Line owner and immutable source CEL");
        const auto image = reopened.composite(depth);
        check(image.pixel(10, 15) == Pixel::rgba8(255, 0, 0) && image.pixel(20, 15) == Pixel::rgba8(255, 0, 0) &&
                  image.pixel(30, 15) == Pixel::rgba8(255, 0, 0) && image.pixel(15, 15) == Pixel::rgba8(0, 0, 255) &&
                  image.pixel(25, 15) == Pixel::rgba8(0, 0, 255),
              "actual RGBA renders both inherited panels and all retained source Line pieces after slot reuse");
        Document document(decode_cel(before));
        document.commit(document.data, "Aliased Line conversion", HistorySelection::PreserveCurrent);
        document.data = s.document;
        document.undo();
        check(encode_cel(document.data) == before, "same-slot reuse Undo restores complete prior target");
        document.redo();
        check(encode_cel(document.data) == output,
              "same-slot reuse Redo preserves rebuilt native LC ownership and split panels");
    }
}
Scene alias_target(int depth, int right) {
    auto s = containing_target(depth);
    const std::array<VectorFaceVertex, 4> points{{{0, 0}, {right, 0}, {right, 480}, {0, 480}}};
    for (int i = 0; i < 4; ++i) {
        const auto a = points[std::size_t(i)], b = points[std::size_t((i + 1) % 4)];
        s.archive.base.vertices[std::size_t(i)].value.x = a.x;
        s.archive.base.vertices[std::size_t(i)].value.y = a.y;
        auto& sc = s.archive.base.subcurves[std::size_t(i)].value;
        sc.control_x = (a.x + b.x) / 2;
        sc.control_y = (a.y + b.y) / 2;
        s.archive.base.models[std::size_t(i)].value.scalars = {
            std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x) + 1, std::max(a.y, b.y) + 1, 0, 0, 0, 0};
    }
    s.archive.regions[1].value.outer.archived_bounds = {0, 0, right + 1, 481};
    s.archive.loops[0].value.archived_bounds = {0, 0, right + 1, 481};
    s.document.layers[0].specific = encode_vector_paint_archive(s.archive);
    return s;
}
void aliased_target_intersections() {
    for (int depth : {32, 64})
        for (int right : {640, 240}) {
            const bool crossing = right == 240;
            const auto src = aliased_source(depth);
            auto s = alias_target(depth, right);
            const auto before = encode_cel(s.document), input = encode_cel(src.document);
            const auto result = apply(s, src);
            // 5D0950 preserves the repeated suffix LC0 occurrence. Crossing splits
            // MC10 before its second array visit;5BBE40 must consume its cleared slot
            // cell and retain its residual pointer, or the true target pass throws.
            check(result.line_occurrences == std::vector<int>{0, 1, 2, 0} &&
                      vector_line_plane_references(s.document.layers[0].planes[1]) == std::vector<int>{0, 1, 2},
                  "crossing and contained controls preserve native repeated LC occurrences and actual live ownership");
            check(
                result.affected.models == (crossing ? std::vector<int>{1} : std::vector<int>{}) &&
                    result.affected.regions == (crossing ? std::vector<int>{0, 1} : std::vector<int>{1}),
                "aliased crossing consumes the original target boundary and both side Regions while contained control has no target MC interactions");
            const auto output = encode_cel(s.document);
            const auto reopened = decode_cel(output);
            const auto pixels = s.document.composite(depth);
            check(
                encode_cel(reopened) == output && reopened.composite(depth).same_pixels(pixels) &&
                    encode_cel(src.document) == input,
                "complete alias interaction CEL and full RGBA replay exactly while immutable source remains unchanged");
            check(
                pixels.pixel(10, 15) == Pixel::rgba8(255, 0, 0) && pixels.pixel(20, 15) == Pixel::rgba8(255, 0, 0) &&
                    pixels.pixel(30, 15) == Pixel::rgba8(255, 0, 0) && pixels.pixel(5, 15) == Pixel::rgba8(0, 0, 255) &&
                    pixels.pixel(12, 15) == Pixel::rgba8(0, 0, 255) &&
                    (crossing ? (pixels.pixel(17, 15).a == 0 && pixels.pixel(25, 15).a == 0)
                              : (pixels.pixel(17, 15) == Pixel::rgba8(0, 0, 255) &&
                                 pixels.pixel(25, 15) == Pixel::rgba8(0, 0, 255))),
                "source line geometry and target boundary independently determine retained red lines, blue inherited overlap and transparent outside");
            const auto path =
                std::filesystem::temp_directory_path() /
                ("retas-line-paint-alias-" + std::to_string(right) + "-" + std::to_string(depth) + ".cel");
            write_file_atomic(path, output);
            const auto disk = decode_cel(read_file(path));
            check(encode_cel(disk) == output && disk.composite(depth).same_pixels(pixels),
                  "actual saved alias target CEL reopens with exact complete graph and full RGBA");
            Document history(decode_cel(before));
            history.commit(history.data, "Aliased Line target interaction", HistorySelection::PreserveCurrent);
            history.data = s.document;
            history.undo();
            check(encode_cel(history.data) == before,
                  "alias interaction Undo restores all original target pools and owner chains");
            history.redo();
            check(encode_cel(history.data) == output && history.data.composite(depth).same_pixels(pixels),
                  "alias interaction Redo restores complete target CEL and RGBA");
            auto cancelled = alias_target(depth, right);
            std::stop_source stop;
            stop.request_stop();
            bool rejected{};
            try {
                apply(cancelled, src, false, true, stop.get_token());
            } catch (const std::exception&) {
                rejected = true;
            }
            check(
                rejected && encode_cel(cancelled.document) == before && encode_cel(src.document) == input,
                "pre-cancelled alias interaction discards the private candidate atomically and preserves immutable source");
        }
}
void reverse_and_pure_sources() {
    for (int depth : {32, 64}) {
        auto s = containing_target(depth);
        const auto src = source(depth, 0x24400000, 0x21220001, 8192, true);
        const auto input = encode_cel(src.document);
        const auto r = apply(s, src, true, false);
        check(
            r.line_occurrences == std::vector<int>{0} &&
                members(record(s.archive.base.lines, 0).value.members, {{4, 1}, {5, 1}, {6, 1}, {7, 1}}) &&
                members(s.archive.regions.back().value.outer.members, {{4, 0}, {7, 0}, {6, 0}, {5, 0}}),
            "reverse source selectors become forward LC members while positive Region uses reverse sides without sampler selector filtering");
        const auto output = encode_cel(s.document);
        const auto reopened = decode_cel(output);
        check(encode_cel(reopened) == output && encode_cel(src.document) == input &&
                  reopened.composite(depth).pixel(15, 15) == Pixel::rgba8(0, 0, 255) &&
                  reopened.composite(depth).pixel(10, 15) == Pixel::rgba8(255, 0, 0),
              "reverse single-LC conversion inherits target Face and renders stored line from actual reopened CEL");
        for (unsigned alias : {0x21110001u, 0x21120001u}) {
            auto actual = expected_rectangle(depth);
            actual.document.layers[0].planes[1].family = alias;
            Source plain;
            plain.document = actual.document;
            plain.archive = decode_vector_paint_archive(plain.document.layers[0]).base;
            plain.lines = {0};
            const auto source_bytes = encode_cel(plain.document);
            s = destination(depth);
            const auto converted = apply(s, plain, false, true, {}, 0, 1);
            check(
                converted.line_occurrences == std::vector<int>{0} && s.archive.base.lines.size() == 1 &&
                    s.archive.faces.empty() && encode_cel(plain.document) == source_bytes,
                "actual Paint-owned pure-Line source is consumed by typed base geometry without copying or inventing source Region materials");
            check(encode_cel(decode_cel(encode_cel(s.document))) == encode_cel(s.document),
                  "both real Paint pure-Line aliases produce persistent retained-Line conversion output");
        }
    }
}
// Independent648000+649290 integer oracle: AA2 two opaque red samples
// and two partial red samples7C00/7000 flush beneath opaque blue. Native64
// full flush narrows partial samples toalpha00FF; A>>8 weight becomes0.
// Resolvealpha=(2*FFFF+2*00FF)>>2=807F, whileRGB stays exact redFFFF.
void variable_width() {
    for (int depth : {32, 64}) {
        auto src = source(depth);
        for (std::size_t i = 0; i < 4; ++i) {
            src.archive.models[i].value.flags = 1;
            src.archive.subcurves[i].value.scales = {int(2 * i), int(2 * i + 1)};
            src.archive.scales.push_back({int(2 * i), {0x3f000000, 0}, {}});
            src.archive.scales.push_back({int(2 * i + 1), {0x3f800000, 0x3f800000}, {}});
        }
        src.archive.high_water[1] = 7;
        src.document.layers[0].specific = encode_vector_line_archive(src.archive);
        auto s = containing_target(depth);
        const auto input = encode_cel(src.document);
        apply(s, src);
        check(
            s.archive.base.scales.size() == 8 &&
                std::ranges::all_of(s.archive.base.models,
                                    [](const auto& m) { return m.value.line < 0 || (m.value.flags & 3) == 1; }) &&
                s.archive.base.lines[0].value.half_width_bits == 0x41800000,
            "variable-width source profiles survive Region conversion and endpoint repair instead of being replaced by fixed-width lines");
        check(record(s.archive.base.scales, 0).value.scale_bits == 0x3f000000 &&
                  record(s.archive.base.scales, 1).value.scale_bits == 0x3f800000 &&
                  record(s.archive.base.scales, 0).value.parameter_bits == 0 &&
                  record(s.archive.base.scales, 1).value.parameter_bits == 0x3f800000,
              "actual typed clone retains the native two-node width profile payload through closure normalization");
        const auto output = encode_cel(s.document);
        const auto reopened = decode_cel(output);
        const auto image = reopened.composite(depth);
        const auto boundary = image.pixel(10, 15);
        const auto path =
            std::filesystem::temp_directory_path() / ("retas-line-paint-variable-" + std::to_string(depth) + ".cel");
        write_file_atomic(path, output);
        const auto disk = decode_cel(read_file(path));
        check(encode_cel(disk) == output && disk.composite(depth).pixel(15, 15) == Pixel::rgba8(0, 0, 255),
              "actual saved variable-width target CEL reopens from disk through the public file reader");
        const auto expected = depth == 32 ? Pixel::rgba8(186, 0, 68) : Pixel{65535, 0, 0, 0x807f};
        check(
            encode_cel(reopened) == output && encode_cel(src.document) == input && boundary == expected &&
                image.pixel(15, 15) == Pixel::rgba8(0, 0, 255),
            "actual variable-width Line plus inherited Face preserves native32 mix and64 low-byte full-flush AA2 resolve from reopened CEL");
    }
}
void no_affected_regions() {
    for (int depth : {32, 64}) {
        auto s = destination(depth);
        s.archive.regions.clear();
        s.archive.border.regions.clear();
        s.archive.face_high_water[1] = -1;
        s.document.layers[0].specific = encode_vector_paint_archive(s.archive);
        auto src = source(depth);
        src.archive.lines[0].value.half_width_bits = 0;
        src.archive.lines[0].value.archived_bounds = {200, 200, 201, 201};
        src.document.layers[0].specific = encode_vector_line_archive(src.archive);
        const auto r = apply(s, src);
        auto wanted = expected_rectangle(depth);
        wanted.archive.face_high_water[1] = 1;
        wanted.archive.border.regions = {0, 1};
        wanted.archive.regions[1].index = 1;
        wanted.archive.regions[1].value.outer.region = 1;
        for (auto& m : wanted.archive.base.models)
            m.value.targets[1] = 1;
        wanted.document.layers[0].specific = encode_vector_paint_archive(wanted.archive);
        check(
            r.affected.models.empty() && r.affected.regions.empty() && r.new_regions == std::vector<int>{0, 1} &&
                r.line_occurrences == std::vector<int>{0},
            "legitimate empty target Border skips5D2A00/5C2410 while retaining emitted base/positive Regions and native Line array");
        check(r.context_dirty == VectorBounds{200, 200, 201, 201},
              "no-target-pass converter dirty remains the source saved box without leaking larger5C3DD0 group dirty");
        check(encode_cel(s.document) == encode_cel(wanted.document) &&
                  encode_cel(decode_cel(encode_cel(s.document))) == encode_cel(wanted.document),
              "no affected Regions path matches independent complete CEL creation order and ownership literals");
    }
}
void translated_literal() {
    for (int depth : {32, 64}) {
        auto src = source(depth);
        src.archive.lines[0].value.half_width_bits = 0;
        src.archive.lines[0].value.archived_bounds = {160, 160, 321, 321};
        src.document.layers[0].specific = encode_vector_line_archive(src.archive);
        const auto input = encode_cel(src.document);
        auto s = destination(depth);
        const auto r = apply(s, src, false, true, {}, 0, 0, {16, 32});
        auto wanted = expected_rectangle(depth);
        auto& a = wanted.archive;
        for (auto& v : a.base.vertices) {
            v.value.x += 16;
            v.value.y += 32;
        }
        for (auto& sc : a.base.subcurves) {
            sc.value.control_x += 16;
            sc.value.control_y += 32;
        }
        for (auto& m : a.base.models)
            for (int i = 0; i < 8; ++i)
                m.value.scalars[std::size_t(i)] += i % 2 ? 32 : 16;
        const auto shift = [](VectorBounds& b) {
            b.left += 16;
            b.right += 16;
            b.top += 32;
            b.bottom += 32;
        };
        for (auto& line : a.base.lines)
            shift(line.value.archived_bounds);
        for (auto& region : a.regions)
            if (!region.value.outer.members.empty())
                shift(region.value.outer.archived_bounds);
        for (auto& loop : a.loops)
            shift(loop.value.archived_bounds);
        wanted.document.layers[0].specific = encode_vector_paint_archive(a);
        check(
            r.context_dirty == VectorBounds{176, 192, 337, 353} &&
                encode_cel(s.document) == encode_cel(wanted.document),
            "integer matrix translation moves source frozen query and complete native LC/Region geometry without scaling width or DPI");
        check(encode_cel(decode_cel(encode_cel(s.document))) == encode_cel(wanted.document) &&
                  encode_cel(src.document) == input,
              "translated full CEL persists exact controls, cached damage, pool identities and immutable source");
    }
}
}  // namespace
int main() {
    try {
        ordinary();
        literal_zero_width();
        empty_and_duplicate();
        atomic_rejections();
        contained_material();
        target_intersections();
        retained_alias();
        aliased_target_intersections();
        reverse_and_pure_sources();
        no_affected_regions();
        translated_literal();
        variable_width();
        std::cout << checks << " vector Line-to-Paint converter checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
