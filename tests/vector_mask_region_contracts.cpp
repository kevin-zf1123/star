#include "vector_load_expectations.hpp"
#include "../src/vector/geometry/vector_mask_region.hpp"
#include "../src/vector/geometry/vector_mask_contour.hpp"
#include "../src/vector/geometry/vector_boundary_source_copy.hpp"
#include <iostream>

namespace {
using namespace retas;
using namespace retas::vector_graph_detail;
int checks{};
void check(bool value, const char* reason) {
    ++checks;
    if (!value)
        throw std::runtime_error(reason);
}
constexpr std::uint64_t green = 0x123456789abcdeffull;
struct Scene {
    DocumentData document;
    VectorPaintArchive archive;
    std::vector<int> lines;
};
void references(Writer& writer, const std::vector<int>& ids) {
    writer.i32(int(ids.size()));
    for (int id : ids)
        writer.i32(id);
}
Scene blank(int depth) {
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
    return s;
}
void polygon(Scene& s, const std::vector<VectorFaceVertex>& points) {
    const int line = int(s.archive.base.lines.size()), start = int(s.archive.base.vertices.size());
    VectorLine lc;
    lc.half_width_bits = 0;
    lc.color = 0xffff000000000000ull;
    for (auto p : points) {
        const int id = int(s.archive.base.vertices.size());
        s.archive.base.vertices.push_back({id, {p.x, p.y, {}}, {}});
        s.archive.border.vertices.push_back(id);
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        const std::size_t next = (i + 1) % points.size();
        const int model = int(s.archive.base.models.size()), sub = int(s.archive.base.subcurves.size()),
                  a = start + int(i), b = start + int(next);
        const auto left = points[i], right = points[next];
        const VectorBounds box{std::min(left.x, right.x), std::min(left.y, right.y), std::max(left.x, right.x) + 1,
                               std::max(left.y, right.y) + 1};
        s.archive.base.subcurves.push_back(
            {sub, {a, b, (left.x + right.x) / 2, (left.y + right.y) / 2, model, {}}, {}});
        s.archive.base.vertices[std::size_t(a)].value.subcurves.push_back(sub);
        s.archive.base.vertices[std::size_t(b)].value.subcurves.push_back(sub);
        VectorModelCurve m;
        m.flags = 3;
        m.line = line;
        m.subcurves = {sub};
        m.targets = {-1, -1};
        m.crosspoints = {-1, -1};
        m.scalars = {box.left, box.top, box.right, box.bottom, 0, 0, 0, 0};
        s.archive.base.models.push_back({model, m, {}});
        s.archive.border.models.push_back(model);
        lc.members.push_back({model, 1});
        unite(lc.archived_bounds, box);
    }
    s.archive.base.lines.push_back({line, lc, {}});
    s.lines.push_back(line);
    s.archive.base.high_water = {int(s.archive.base.vertices.size()) - 1, -1, int(s.archive.base.subcurves.size()) - 1,
                                 int(s.archive.base.models.size()) - 1,   -1, line};
}
void encode(Scene& s) {
    Writer lines;
    references(lines, s.lines);
    s.document.layers[0].planes[1].specific = lines.data;
    s.document.layers[0].specific = encode_vector_paint_archive(s.archive);
}
vector_mask_detail::RegionConversion apply(Scene& s, std::stop_token stop = {}) {
    auto candidate = s;
    auto& owner = candidate.document.layers[0];
    std::uint64_t wire = owner.specific.size(),
                  nodes = candidate.archive.base.vertices.size() + candidate.archive.base.subcurves.size() +
                          candidate.archive.base.models.size() + candidate.archive.base.lines.size() +
                          candidate.archive.regions.size(),
                  refs{}, storage{}, work{};
    refs = candidate.archive.border.vertices.size() + candidate.archive.border.models.size() +
           candidate.archive.border.regions.size() + candidate.lines.size();
    for (const auto& v : candidate.archive.base.vertices)
        refs += v.value.subcurves.size();
    for (const auto& m : candidate.archive.base.models)
        refs += m.value.subcurves.size();
    for (const auto& line : candidate.archive.base.lines)
        refs += line.value.members.size();
    std::map<int, std::size_t> line_planes;
    for (int line : candidate.lines)
        line_planes[line] = 1;
    Editor e(candidate.archive.base, &candidate.archive, owner, BorderOwnerTag{}, wire, nodes, refs, storage, work,
             stop);
    e.owner.lines = candidate.lines;
    vector_boundary_detail::Integrator target(e);
    auto result = vector_mask_detail::materialize_samples(target, candidate.lines, line_planes, 0, green);
    owner.specific = encode_vector_paint_archive(candidate.archive);
    s = std::move(candidate);
    return result;
}
std::uint64_t live_refs(const Scene& s) {
    const auto& a = s.archive;
    std::uint64_t refs = a.border.vertices.size() + a.border.models.size() + a.border.regions.size() + s.lines.size();
    for (const auto& v : a.base.vertices)
        refs += v.value.subcurves.size();
    for (const auto& m : a.base.models) {
        refs += m.value.subcurves.size();
        for (int id : m.value.crosspoints)
            refs += id >= 0;
    }
    for (const auto& sc : a.base.subcurves)
        refs += sc.value.scales.size();
    for (const auto& line : a.base.lines)
        refs += line.value.members.size();
    for (const auto& r : a.regions)
        refs += r.value.outer.members.size() + r.value.holes.size() + r.value.faces.size();
    for (const auto& loop : a.loops)
        refs += loop.value.members.size();
    for (const auto& p : s.document.layers[0].planes)
        if (p.family == 0x22100001 || p.family == 0x22100002) {
            vector_material_detail::PaintLists lists(p);
            for (const auto& ids : lists.ids)
                refs += ids.size();
        }
    return refs;
}
void copy_to_target(const Scene& source, const vector_mask_detail::RegionConversion& converted) {
    const int depth = source.document.layers[0].common.depth;
    auto s = blank(depth);
    polygon(s, {{0, 0}, {640, 0}, {640, 480}, {0, 480}});
    encode(s);
    (void)apply(s);
    s.archive.faces[0].value.color = 0xffff00000000ffffull;
    encode(s);
    const auto before = encode_cel(s.document), source_before = encode_cel(source.document);
    auto candidate = s;
    auto& a = candidate.archive;
    auto& owner = candidate.document.layers[0];
    std::uint64_t wire = owner.specific.size(),
                  nodes = a.base.vertices.size() + a.base.subcurves.size() + a.base.models.size() + a.regions.size() +
                          a.loops.size() + a.faces.size(),
                  refs = live_refs(candidate), storage{}, work{};
    Editor e(a.base, &a, owner, BorderOwnerTag{}, wire, nodes, refs, storage, work, {});
    vector_boundary_detail::Integrator target(e);
    VectorBounds bounds;
    for (auto& r : source.archive.regions)
        unite(bounds, r.value.outer.archived_bounds);
    auto affected = vector_boundary_detail::query_candidates(target, bounds);
    vector_boundary_detail::SourceCopySettings settings;
    settings.selected = converted.selected_regions;
    const auto copied =
        vector_boundary_detail::copy_source(target, source.archive, source.document.layers[0], settings);
    check(
        copied.lines.empty() && copied.face_clones.empty() &&
            copied.new_regions.size() == source.archive.border.regions.size(),
        "PlaneMapEmpty target copy consumes all real scratch Regions without copying ephemeral Line header or source Faces");
    auto repair = vector_boundary_detail::run(e, vector_boundary_detail::source_pointer_ordered_models(copied),
                                              affected.models, affected.regions, {}, target.face_planes());
    auto selected = copied.selected_regions;
    target.commit_regions(repair, copied.new_regions, affected.regions, false, &selected, nullptr);
    VectorBounds dirty;
    target.merge_exteriors_once(dirty);
    for (int id : selected)
        for (int face : record(a.regions, id).value.faces)
            if (target.face_planes().at(face) == 0) {
                auto& value = record(a.faces, face).value;
                check(value.flags == 1 && value.color == 0xffff00000000ffffull,
                      "native target Region integration inherits the old containing Paint Face before recolor");
                value.color = green;
                break;
            }
    (void)target.materialize_regions(selected);
    target.publish();
    owner.specific = encode_vector_paint_archive(a);
    s = std::move(candidate);
    const auto after = encode_cel(s.document);
    const auto reopened = decode_cel(after);
    const auto image = reopened.composite(depth);
    const Pixel expected = depth == 32 ? Pixel::rgba8(0xde, 0x9a, 0x56, 0x12) : Pixel{0xdeff, 0x9abc, 0x5678, 0x1234};
    check(image.pixel(5, 5) == expected && image.pixel(30, 20) == Pixel::rgba8(255, 0, 0) &&
              image.pixel(45, 20).a == 0 && encode_cel(reopened) == retas_test::load_expectation::file(after),
          "actual target CEL save/reopen and RGBA preserve recolored patch, old container material and exterior");
    check(encode_cel(source.document) == source_before,
          "target source-copy consumption cannot mutate raw cleanup DTO or scratch Paint source bytes");
    Document document(decode_cel(before));
    document.commit(document.data, "Copy mask Region", HistorySelection::PreserveCurrent);
    document.data = s.document;
    document.undo();
    check(encode_cel(document.data) == before,
          "public Document Undo restores target before actual source copy and Region integration");
    document.redo();
    check(encode_cel(document.data) == after,
          "public Document Redo restores persisted target geometry and recolored Faces");
}
std::vector<VectorLineMember> forward(int base) {
    return {{base, 1}, {base + 1, 1}, {base + 2, 1}, {base + 3, 1}};
}
std::vector<VectorLineMember> inverse(int base) {
    return {{base, 0}, {base + 3, 0}, {base + 2, 0}, {base + 1, 0}};
}
Scene expected_disjoint(Scene s) {
    // Independent5C3DD0/5BEEC0/5D15F0 literals. Equal extent keys put the
    // later discovered right inverse loop before the left one.
    s.archive.base.lines.clear();
    s.lines.clear();
    for (auto& m : s.archive.base.models)
        m.value.line = -1;
    const std::array<VectorBounds, 2> boxes{{{16, 16, 177, 177}, {336, 16, 497, 177}}};
    s.archive.loops = {{0, {inverse(4), 0, boxes[1], {}}, {}}, {1, {inverse(0), 0, boxes[0], {}}, {}}};
    s.archive.regions[0].value.holes = {0, 1};
    for (int i = 0; i < 2; ++i) {
        const int region = 2 + i;
        s.archive.regions.push_back({region, {{forward(4 * i), region, boxes[std::size_t(i)], {}}, {}, {i}}, {}});
        s.archive.border.regions.push_back(region);
        s.archive.faces.push_back({i, {region, 1, green, -1}, {}});
        for (int j = 0; j < 4; ++j) {
            auto& m = s.archive.base.models[std::size_t(4 * i + j)].value;
            m.target_kinds = {0, 1};
            m.targets = {i == 0 ? 1 : 0, region};
        }
    }
    s.archive.face_high_water = {1, 3, 1, -1, -1, -1};
    Writer paint;
    references(paint, {0, 1});
    paint.i32(0);
    paint.i32(0);
    s.document.layers[0].planes[0].specific = paint.data;
    encode(s);
    return s;
}
void disjoint_cases() {
    for (int depth : {32, 64}) {
        auto s = blank(depth);
        polygon(s, {{16, 16}, {176, 16}, {176, 176}, {16, 176}});
        polygon(s, {{336, 16}, {496, 16}, {496, 176}, {336, 176}});
        encode(s);
        const auto before = encode_cel(s.document);
        const auto wanted = expected_disjoint(s);
        const auto result = apply(s);
        check(
            result.regions == std::vector<int>{0, 2, 3} && result.selected_regions == std::vector<int>{2, 3} &&
                result.faces == std::vector<int>{0, 1} && result.context_dirty == VectorBounds{16, 16, 497, 177},
            "two contours emit live Region identities, selected source sides and scratch Faces after one exterior merge");
        check(
            encode_cel(s.document) == encode_cel(wanted.document),
            "complete disjoint CEL matches independent MC sides, inverse hole tie order, base release H and LC soft-release literals");
        check(encode_cel(decode_cel(encode_cel(s.document))) ==
                  retas_test::load_expectation::from_document(wanted.document),
              "scratch multi-contour graph reopens through native CEL framing");
        const auto image = s.document.composite(depth);
        const Pixel expected =
            depth == 32 ? Pixel::rgba8(0xde, 0x9a, 0x56, 0x12) : Pixel{0xdeff, 0x9abc, 0x5678, 0x1234};
        check(
            image.pixel(5, 5) == expected && image.pixel(25, 5) == expected && image.pixel(15, 5).a == 0,
            "actual RGBA reader consumes two separate selected scratch Faces and leaves the space between them transparent");
        Document d(decode_cel(before));
        d.commit(d.data, "Mask regions", HistorySelection::PreserveCurrent);
        d.data = s.document;
        const auto after = encode_cel(d.data);
        d.undo();
        check(encode_cel(d.data) == before,
              "scratch Region transaction restores all source LCs and topology with Undo");
        d.redo();
        check(encode_cel(d.data) == after, "scratch Region transaction replays full graph and Face state with Redo");
    }
}
Scene expected_nested(Scene s) {
    const std::array<VectorBounds, 3> boxes{{{16, 16, 497, 497}, {128, 128, 385, 385}, {160, 160, 225, 225}}};
    s.archive.base.lines.clear();
    s.lines.clear();
    for (auto& m : s.archive.base.models)
        m.value.line = -1;
    s.archive.loops = {{0, {inverse(0), 0, boxes[0], {}}, {}},
                       {1, {forward(4), 2, boxes[1], {}}, {}},
                       {2, {inverse(8), 3, boxes[2], {}}, {}}};
    s.archive.regions[0].value.holes = {0};
    s.archive.regions.push_back({2, {{forward(0), 2, boxes[0], {}}, {1}, {0}}, {}});
    s.archive.regions.push_back({3, {{inverse(4), 3, boxes[1], {}}, {2}, {}}, {}});
    s.archive.regions.push_back({4, {{forward(8), 4, boxes[2], {}}, {}, {1}}, {}});
    s.archive.border.regions = {0, 2, 3, 4};
    s.archive.faces = {{0, {2, 1, green, -1}, {}}, {1, {4, 1, green, -1}, {}}};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 4; ++j) {
            auto& m = s.archive.base.models[std::size_t(4 * i + j)].value;
            m.target_kinds = i == 1 ? std::array<int, 2>{1, 0} : std::array<int, 2>{0, 1};
            m.targets = i == 0   ? std::array<int, 2>{0, 2}
                        : i == 1 ? std::array<int, 2>{3, 1}
                                 : std::array<int, 2>{2, 4};
        }
    s.archive.face_high_water = {2, 4, 1, -1, -1, -1};
    Writer paint;
    references(paint, {0, 1});
    paint.i32(0);
    paint.i32(0);
    s.document.layers[0].planes[0].specific = paint.data;
    encode(s);
    return s;
}
void nested_cases() {
    for (int depth : {32, 64}) {
        auto s = blank(depth);
        polygon(s, {{16, 16}, {496, 16}, {496, 496}, {16, 496}});
        polygon(s, {{128, 128}, {128, 384}, {384, 384}, {384, 128}});
        polygon(s, {{160, 160}, {224, 160}, {224, 224}, {160, 224}});
        encode(s);
        const auto expected = expected_nested(s);
        const auto result = apply(s);
        check(
            result.regions == std::vector<int>{0, 2, 3, 4} && result.selected_regions == std::vector<int>{2, 4} &&
                result.faces == std::vector<int>{0, 1},
            "nested source direction filtering keeps the middle void Region topology while only outer and island receive Faces");
        check(
            encode_cel(s.document) == encode_cel(expected.document),
            "complete nested CEL matches independent positive discovery, descending negative attachment, source LC direction and sparse-pool literals");
        const auto image = s.document.composite(depth);
        check(
            image.pixel(3, 3).a != 0 && image.pixel(9, 9).a == 0 && image.pixel(12, 12).a != 0 &&
                image.pixel(33, 3).a == 0,
            "actual RGBA reader displays nested outer, void, island and exterior from persistent Region and Face ownership");
    }
}
Scene expected_bowtie(Scene s) {
    // Native5BBE40/5B9B70 cuts reuse the released first SC/MC slot for the
    // second original span; new model outline caches are refreshed at width0.
    auto& a = s.archive;
    a.base.vertices[0].value.subcurves = {3, 4};
    a.base.vertices[1].value.subcurves = {1, 5};
    a.base.vertices[2].value.subcurves = {1, 0};
    a.base.vertices[3].value.subcurves = {3, 6};
    a.base.vertices.push_back({4, {96, 96, {4, 5, 0, 6}}, {}});
    a.border.vertices.push_back(4);
    a.base.subcurves = {{0, {2, 4, 56, 136, 0, {}}, {}},  {1, {1, 2, 96, 176, 1, {}}, {}},
                        {3, {3, 0, 96, 16, 3, {}}, {}},   {4, {0, 4, 56, 56, 4, {}}, {}},
                        {5, {4, 1, 136, 136, 5, {}}, {}}, {6, {4, 3, 136, 56, 6, {}}, {}}};
    a.base.models.clear();
    const std::array<int, 6> ids{{0, 1, 3, 4, 5, 6}};
    const std::array<VectorBounds, 6> boxes{{{16, 96, 97, 177},
                                             {16, 176, 177, 177},
                                             {16, 16, 177, 17},
                                             {16, 16, 97, 97},
                                             {96, 96, 177, 177},
                                             {96, 16, 177, 97}}};
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const int id = ids[i];
        const auto b = boxes[i];
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.subcurves = {id};
        m.crosspoints = {-1, -1};
        const bool upper = id == 3 || id == 4 || id == 6;
        m.target_kinds = upper ? std::array<int, 2>{1, 0} : std::array<int, 2>{0, 1};
        m.targets = upper ? std::array<int, 2>{2, 0} : std::array<int, 2>{0, 3};
        m.scalars = {b.left, b.top, b.right, b.bottom, 0, 0, 0, 0};
        if (id != 1 && id != 3)
            for (int n = 0; n < 4; ++n)
                m.scalars[std::size_t(n + 4)] = m.scalars[std::size_t(n)];
        a.base.models.push_back({id, m, {}});
    }
    a.border.models = {1, 3, 4, 5, 0, 6};
    a.base.lines.clear();
    s.lines.clear();
    a.base.high_water = {4, -1, 6, 6, -1, -1};
    a.face_high_water = {0, 3, 0, -1, -1, -1};
    a.loops = {{0, {{{4, 1}, {0, 0}, {1, 0}, {5, 0}, {6, 1}, {3, 1}}, 0, {16, 16, 177, 177}, {}}, {}}};
    a.regions[0].value.holes = {0};
    a.regions.push_back({2, {{{{4, 0}, {3, 0}, {6, 0}}, 2, {16, 16, 177, 97}, {}}, {}, {}}, {}});
    a.regions.push_back({3, {{{{5, 1}, {1, 1}, {0, 1}}, 3, {16, 96, 177, 177}, {}}, {}, {0}}, {}});
    a.border.regions = {0, 2, 3};
    a.faces = {{0, {3, 1, green, -1}, {}}};
    Writer paint;
    references(paint, {0});
    paint.i32(0);
    paint.i32(0);
    s.document.layers[0].planes[0].specific = paint.data;
    encode(s);
    return s;
}
void self_cross_cases() {
    for (int depth : {32, 64}) {
        auto s = blank(depth);
        polygon(s, {{16, 16}, {176, 176}, {16, 176}, {176, 16}});
        encode(s);
        const auto expected = expected_bowtie(s);
        const auto result = apply(s);
        const auto& a = s.archive;
        check(
            result.regions == std::vector<int>{0, 2, 3} && result.selected_regions == std::vector<int>{3} &&
                result.faces == std::vector<int>{0},
            "native bow-tie normalization selects the source-forward lower positive contour and retains the reverse upper Region without a Face");
        check(
            a.base.vertices.size() == 5 && a.base.subcurves.size() == 6 && a.base.models.size() == 6 &&
                a.base.lines.empty() && a.base.vertices[4].value.x == 96 && a.base.vertices[4].value.y == 96,
            "self intersection creates one shared integer Vertex and splits both original spans before contour discovery");
        const auto& upper = a.regions[1].value.outer;
        const auto& lower = a.regions[2].value.outer;
        const auto& outside = a.loops[0].value;
        const auto equals = [](const std::vector<VectorLineMember>& input,
                               const std::vector<VectorLineMember>& expected) {
            return std::ranges::equal(input, expected,
                                      [](auto a, auto b) { return a.model == b.model && a.selector == b.selector; });
        };
        check(
            upper.archived_bounds == VectorBounds{16, 16, 177, 97} &&
                lower.archived_bounds == VectorBounds{16, 96, 177, 177} &&
                outside.archived_bounds == VectorBounds{16, 16, 177, 177} &&
                equals(upper.members, {{4, 0}, {3, 0}, {6, 0}}) && equals(lower.members, {{5, 1}, {1, 1}, {0, 1}}) &&
                equals(outside.members, {{4, 1}, {0, 0}, {1, 0}, {5, 0}, {6, 1}, {3, 1}}),
            "bow-tie directed fan predecessor yields independent exact contour membership, native pool reuse and saved boxes");
        check(
            encode_cel(s.document) == encode_cel(expected.document),
            "complete bow-tie CEL matches independent ordered cuts, controls, adjacency, model caches, ownership and pool high-water literals");
        const auto image = s.document.composite(depth);
        if (image.pixel(6, 9).a == 0) {
            try {
                (void)project_vector_paint_plane(a, s.document.layers[0], 0);
            } catch (const std::exception& ex) {
                std::cerr << "bow-tie reader: " << ex.what() << '\n';
            }
        }
        check(
            image.pixel(6, 9).a != 0 && image.pixel(6, 3).a == 0 && image.pixel(13, 9).a == 0,
            "actual RGBA follows native selected-side Face filtering after self intersection rather than filling every bounded face");
        const auto bytes = encode_cel(s.document);
        check(encode_cel(decode_cel(bytes)) == retas_test::load_expectation::file(bytes),
              "self-intersection Vertex identity, CP and sparse graph headers reopen without repair");
    }
}
void peer_cross_cases() {
    for (int depth : {32, 64}) {
        auto s = blank(depth);
        polygon(s, {{16, 16}, {176, 16}, {176, 176}, {16, 176}});
        polygon(s, {{96, 96}, {256, 96}, {256, 256}, {96, 256}});
        encode(s);
        const auto result = apply(s);
        const auto& a = s.archive;
        check(
            result.regions == std::vector<int>{0, 2, 3, 4} && result.selected_regions == std::vector<int>{2, 3} &&
                result.faces == std::vector<int>{0, 1},
            "cross-LC phase recruits later LC spans against the frozen source box and preserves first-member source-direction filtering");
        check(a.base.vertices.size() == 10 && a.base.subcurves.size() == 12 && a.base.models.size() == 12 &&
                  a.base.vertices[8].value.x == 176 && a.base.vertices[8].value.y == 96 &&
                  a.base.vertices[9].value.x == 96 && a.base.vertices[9].value.y == 176,
              "two different source LC intersections split both operand arrays at independent exact integer points");
        const auto equals = [](const std::vector<VectorLineMember>& input,
                               const std::vector<VectorLineMember>& expected) {
            return std::ranges::equal(input, expected,
                                      [](auto a, auto b) { return a.model == b.model && a.selector == b.selector; });
        };
        check(equals(a.regions[1].value.outer.members, {{0, 1}, {8, 1}, {2, 0}, {12, 0}, {10, 1}, {3, 1}}) &&
                  equals(a.regions[2].value.outer.members, {{9, 1}, {1, 1}, {12, 1}, {2, 1}}) &&
                  equals(a.regions[3].value.outer.members, {{9, 0}, {11, 1}, {5, 1}, {6, 1}, {4, 1}, {1, 0}}) &&
                  equals(a.loops[0].value.members, {{0, 0}, {3, 0}, {10, 0}, {4, 0}, {6, 0}, {5, 0}, {11, 0}, {8, 0}}),
              "cross-LC directed fan walk matches independent residual, overlap and exterior membership literals");
        const auto image = s.document.composite(depth);
        check(
            image.pixel(3, 3).a != 0 && image.pixel(9, 9).a != 0 && image.pixel(14, 14).a == 0,
            "real cross-LC RGBA uses the two native selected Regions and retains the unselected right residual topology");
    }
}
void sampled_cases() {
    for (int depth : {32, 64}) {
        auto s = blank(depth);
        BinaryMask mask(9, 9);
        for (int y = 1; y < 8; ++y)
            for (int x = 1; x < 8; ++x)
                mask.set(x, y);
        std::uint64_t work{}, storage{};
        const auto scope = vector_probe_detail::Scope::masked(mask, 16, {0, 0}, {}, {work, {}});
        const auto traced = vector_mask_detail::trace(scope, storage, {work, {}});
        s.archive.base = traced.graph;
        s.archive.border.vertices = traced.vertices;
        s.archive.border.models = traced.models;
        s.lines = traced.lines;
        encode(s);
        const auto result = apply(s);
        check(
            result.regions == std::vector<int>{0, 2} && result.selected_regions == std::vector<int>{2} &&
                result.faces == std::vector<int>{0} && s.archive.base.vertices.size() == 3 &&
                s.archive.base.subcurves.size() == 3 && s.archive.base.models.size() == 3,
            "actual default32/200 sampler feeds native Region conversion and welds separate closing coordinate identities");
        const std::array<VectorFaceVertex, 3> controls{{{104, 16}, {68, 108}, {20, 64}}};
        for (int i = 0; i < 3; ++i) {
            const auto& sub = s.archive.base.subcurves[std::size_t(i)].value;
            check(sub.control_x == controls[std::size_t(i)].x && sub.control_y == controls[std::size_t(i)].y,
                  "sampler-to-Region pipeline preserves independently derived quadratic control payloads");
        }
        const auto image = s.document.composite(depth);
        check(image.pixel(4, 4).a != 0 && image.pixel(8, 4).a == 0 &&
                  encode_cel(decode_cel(encode_cel(s.document))) ==
                      retas_test::load_expectation::from_document(s.document),
              "sampled scratch Face persists and renders through actual CEL and RGBA consumers");
    }
}
void coincident_cases() {
    for (int depth : {32, 64})
        for (int rotate : {0, 1, 2}) {
            auto s = blank(depth);
            std::vector<VectorFaceVertex> left{{16, 16}, {176, 16}, {176, 176}, {16, 176}};
            std::rotate(left.begin(), left.begin() + rotate, left.end());
            polygon(s, left);
            polygon(s, {{176, 16}, {336, 16}, {336, 176}, {176, 176}});
            encode(s);
            const auto result = apply(s);
            // 5B9880 retains peer endpoint identities, appending the source incident
            // chain after peer SC7. Same-plane/zero-width ranking therefore keeps
            // MC7; the losing source span is interior, head or tail respectively.
            const int removed = rotate == 0 ? 1 : rotate == 1 ? 0 : 3;
            check(s.archive.base.vertices.size() == 6 && s.archive.base.models.size() == 7 &&
                      s.archive.base.subcurves.size() == 7 &&
                      std::ranges::find(s.archive.base.models, removed, &VectorPoolRecord<VectorModelCurve>::index) ==
                          s.archive.base.models.end(),
                  "coincident scratch edge welds endpoint identities and frees only the ranked losing MC/SC");
            check(
                result.selected_regions == std::vector<int>{2, 3} && result.faces == std::vector<int>{0, 1} &&
                    result.context_dirty == VectorBounds{16, 16, 337, 177} && s.archive.base.lines.empty() &&
                    s.lines.empty(),
                "head/interior/tail native LC detaches preserve both selected contours before temporary LC soft release");
            const auto image = s.document.composite(depth);
            check(image.pixel(3, 3).a != 0 && image.pixel(15, 3).a != 0 && image.pixel(23, 3).a == 0,
                  "actual Face reader renders both cells sharing the surviving coincident edge");
            const auto bytes = encode_cel(s.document);
            check(encode_cel(decode_cel(bytes)) == retas_test::load_expectation::file(bytes),
                  "coincident LC split and classified-model cleanup leave a complete reopenable graph");
        }
}
void partition_lines(Scene& s, const std::vector<std::vector<int>>& groups) {
    const auto style = s.archive.base.lines.front().value;
    s.archive.base.lines.clear();
    s.lines.clear();
    for (std::size_t i = 0; i < groups.size(); ++i) {
        VectorLine line;
        line.color = style.color;
        line.half_width_bits = style.half_width_bits;
        for (int id : groups[i]) {
            auto& m = record(s.archive.base.models, id).value;
            m.line = int(i);
            line.members.push_back({id, 1});
            unite(line.archived_bounds, {m.scalars[0], m.scalars[1], m.scalars[2], m.scalars[3]});
        }
        s.archive.base.lines.push_back({int(i), line, {}});
        s.lines.push_back(int(i));
    }
    s.archive.base.high_water[5] = int(groups.size()) - 1;
}
Scene expected_duplicate(Scene s, int line_high) {
    auto& a = s.archive;
    std::erase_if(a.base.vertices, [](const auto& v) { return v.index < 4; });
    std::erase_if(a.base.subcurves, [](const auto& v) { return v.index < 4; });
    std::erase_if(a.base.models, [](const auto& v) { return v.index < 4; });
    a.border.vertices = {4, 5, 6, 7};
    a.border.models = {4, 5, 6, 7};
    a.base.vertices[0].value.subcurves = {4, 7};
    a.base.vertices[1].value.subcurves = {4, 5};
    a.base.vertices[2].value.subcurves = {5, 6};
    a.base.vertices[3].value.subcurves = {6, 7};
    for (auto& m : a.base.models) {
        m.value.line = -1;
        m.value.target_kinds = {0, 1};
        m.value.targets = {0, 2};
    }
    a.base.lines.clear();
    s.lines.clear();
    a.base.high_water = {7, -1, 7, 7, -1, line_high};
    a.face_high_water = {0, 2, 0, -1, -1, -1};
    a.loops = {{0, {inverse(4), 0, {16, 16, 177, 177}, {}}, {}}};
    a.regions[0].value.holes = {0};
    a.regions.push_back({2, {{forward(4), 2, {16, 16, 177, 177}, {}}, {}, {0}}, {}});
    a.border.regions = {0, 2};
    a.faces = {{0, {2, 1, green, -1}, {}}};
    Writer paint;
    references(paint, {0});
    paint.i32(0);
    paint.i32(0);
    s.document.layers[0].planes[0].specific = paint.data;
    encode(s);
    return s;
}
void duplicate_cases() {
    for (int depth : {32, 64})
        for (int mode : {0, 1, 2}) {
            auto s = blank(depth);
            polygon(s, {{16, 16}, {176, 16}, {176, 176}, {16, 176}});
            polygon(s, {{16, 16}, {176, 16}, {176, 176}, {16, 176}});
            if (mode == 1)
                partition_lines(s, {{0}, {1}, {2}, {3}, {4, 5, 6, 7}});
            if (mode == 2)
                partition_lines(s, {{0}, {4, 1, 2, 3}, {5, 6, 7}});
            encode(s);
            const auto before = encode_cel(s.document);
            const auto expected = expected_duplicate(s, mode == 0 ? 1 : mode == 1 ? 4 : 2);
            const auto result = apply(s);
            const auto& cleanup = *result.temporary_lines;
            check(
                result.regions == std::vector<int>{0, 2} && result.selected_regions == std::vector<int>{2} &&
                    result.faces == std::vector<int>{0} && encode_cel(s.document) == encode_cel(expected.document),
                "complete duplicate normalization retains the native ranked Paint graph, exact full carrier CEL and one selected Face");
            check(
                cleanup.native_archive_would_fail && cleanup.cursor == 0 &&
                    cleanup.high == (mode == 0   ? 1
                                     : mode == 1 ? 4
                                                 : 2) &&
                    cleanup.tail == -1 &&
                    cleanup.count == (mode == 0   ? -1
                                      : mode == 1 ? -4
                                                  : -2) &&
                    cleanup.head == (mode == 2 ? 1 : -1),
                "exact pre-copy temporary Line header preserves negative count and stale head instead of inventing a valid native Scratch CEL");
            const std::vector<vector_mask_detail::TemporaryLineRelease> wanted =
                mode == 0   ? std::vector<vector_mask_detail::TemporaryLineRelease>{{0, -1, 1, 0, 0, 0, 1, false},
                                                                                    {1, -1, -1, 4, -1, 0, 1, true}}
                : mode == 1 ? std::vector<vector_mask_detail::TemporaryLineRelease>{{0, -1, 1, 0, 0, 0, 4, false},
                                                                                    {1, -1, 2, 0, -1, 0, 4, false},
                                                                                    {2, -1, 3, 0, -2, 0, 4, false},
                                                                                    {3, -1, 4, 0, -3, 0, 4, false},
                                                                                    {4, -1, -1, 4, -4, 0, 4, true}}
                            : std::vector<vector_mask_detail::TemporaryLineRelease>{{0, -1, 1, 0, 1, 0, 2, false},
                                                                                    {1, -1, 2, 1, 0, 0, 2, true},
                                                                                    {2, -1, -1, 3, -1, 0, 2, true},
                                                                                    {0, -1, 1, 0, -2, 0, 2, false}};
            check(
                cleanup.releases == wanted &&
                    cleanup.array == (mode == 0   ? std::vector<int>{0, 1}
                                      : mode == 1 ? std::vector<int>{0, 1, 2, 3, 4}
                                                  : std::vector<int>{0, 1, 2, 0}) &&
                    cleanup.released_sources == (mode == 0   ? std::vector<int>{0}
                                                 : mode == 1 ? std::vector<int>{0, 1, 2, 3}
                                                             : std::vector<int>{0, 0}) &&
                    cleanup.reused_slots == (mode == 2 ? std::vector<int>{0} : std::vector<int>{}),
                "native temporary pointer-array literal processes every dead/aliased slot and actual LC cursor in order");
            const auto bytes = encode_cel(s.document);
            const auto reopened = decode_cel(bytes);
            const auto image = reopened.composite(depth);
            check(
                image.pixel(5, 5).a != 0 && image.pixel(15, 5).a == 0 &&
                    encode_cel(reopened) == retas_test::load_expectation::file(bytes),
                "modern Paint carrier saves/reopens and renders valid surviving geometry while native temporary header remains separately observable");
            Document d(decode_cel(before));
            d.commit(d.data, "Duplicate mask contours", HistorySelection::PreserveCurrent);
            d.data = s.document;
            d.undo();
            check(encode_cel(d.data) == before,
                  "duplicate/singleton/slot-reuse transaction Undo restores the original source LC ownership");
            d.redo();
            check(encode_cel(d.data) == bytes,
                  "duplicate/singleton/slot-reuse transaction Redo restores exact surviving Paint state");
            copy_to_target(s, result);
        }
}
Scene expected_live_reuse(Scene s) {
    auto& a = s.archive;
    std::erase_if(a.base.vertices, [](const auto& v) { return v.index < 4 || v.index == 5 || v.index == 6; });
    std::erase_if(a.base.subcurves, [](const auto& v) { return v.index < 4 || v.index == 5; });
    std::erase_if(a.base.models, [](const auto& v) { return v.index < 4 || v.index == 5; });
    a.border.vertices = {4, 7, 8, 9, 10, 11};
    a.border.models = {4, 6, 7, 8, 9, 10, 11};
    record(a.base.vertices, 4).value.subcurves = {4, 7};
    record(a.base.vertices, 7).value.subcurves = {6, 7};
    record(a.base.vertices, 8).value.subcurves = {8, 11, 4};
    record(a.base.vertices, 9).value.subcurves = {8, 9};
    record(a.base.vertices, 10).value.subcurves = {9, 10};
    record(a.base.vertices, 11).value.subcurves = {10, 11, 6};
    record(a.base.subcurves, 4).value.vertex_b = 8;
    record(a.base.subcurves, 6).value.vertex_a = 11;
    for (auto& r : a.base.models) {
        auto& m = r.value;
        m.line = -1;
        if (r.index == 11) {
            m.target_kinds = {1, 1};
            m.targets = {3, 2};
        } else {
            m.target_kinds = {0, 1};
            m.targets = {0, r.index < 8 ? 3 : 2};
        }
        if (r.index == 4 || r.index == 6) {
            m.scalars[4] = m.scalars[0] - 1;
            m.scalars[5] = m.scalars[1] - 1;
            m.scalars[6] = m.scalars[2] + 1;
            m.scalars[7] = m.scalars[3] + 1;
        }
    }
    a.base.lines.clear();
    s.lines.clear();
    a.base.high_water = {11, -1, 11, 11, -1, 2};
    a.face_high_water = {0, 3, 1, -1, -1, -1};
    a.loops = {{0, {{{8, 0}, {4, 0}, {7, 0}, {6, 0}, {10, 0}, {9, 0}}, 0, {16, 16, 337, 177}, {}}, {}}};
    a.regions[0].value.holes = {0};
    a.regions.push_back({2, {{forward(8), 2, {176, 16, 337, 177}, {}}, {}, {0}}, {}});
    a.regions.push_back({3, {{{{4, 1}, {11, 0}, {6, 1}, {7, 1}}, 3, {16, 16, 177, 177}, {}}, {}, {1}}, {}});
    a.border.regions = {0, 2, 3};
    a.faces = {{0, {2, 1, green, -1}, {}}, {1, {3, 1, green, -1}, {}}};
    Writer paint;
    references(paint, {0, 1});
    paint.i32(0);
    paint.i32(0);
    s.document.layers[0].planes[0].specific = paint.data;
    encode(s);
    return s;
}
void live_reuse_cases() {
    for (int depth : {32, 64}) {
        auto s = blank(depth);
        polygon(s, {{16, 16}, {176, 16}, {176, 176}, {16, 176}});
        polygon(s, {{16, 16}, {176, 16}, {176, 176}, {16, 176}});
        polygon(s, {{176, 16}, {336, 16}, {336, 176}, {176, 176}});
        encode(s);
        const auto wanted = expected_live_reuse(s);
        const auto result = apply(s);
        const auto& cleanup = *result.temporary_lines;
        check(
            encode_cel(s.document) == encode_cel(wanted.document) && result.selected_regions == std::vector<int>{2, 3},
            "duplicate plus adjacent contour matches independent full Paint carrier CEL, peer-ranked shared edge and discovery order");
        const std::vector<vector_mask_detail::TemporaryLineRelease> releases{{0, -1, 1, 2, 2, 0, 2, true},
                                                                             {1, -1, 2, 1, 1, 0, 2, true},
                                                                             {2, -1, -1, 4, 0, 0, 2, true},
                                                                             {0, -1, 1, 0, -1, 0, 2, false}};
        check(
            cleanup.array == std::vector<int>{0, 1, 2, 0} && cleanup.released_sources == std::vector<int>{0} &&
                cleanup.reused_slots == std::vector<int>{0} && cleanup.releases == releases && cleanup.head == 1 &&
                cleanup.tail == -1 && cleanup.count == -1 && cleanup.native_archive_would_fail,
            "old temporary pointer first consumes the live same-slot suffix and its appended alias later processes the cleared tombstone");
        const auto bytes = encode_cel(s.document);
        const auto image = decode_cel(bytes).composite(depth);
        check(
            image.pixel(3, 3).a != 0 && image.pixel(15, 3).a != 0 && image.pixel(23, 3).a == 0 &&
                encode_cel(decode_cel(bytes)) == retas_test::load_expectation::file(bytes),
            "live replacement alias cleanup preserves both actual saved/reopened Paint Faces and outside transparency");
        copy_to_target(s, result);
    }
}
void failure_cases() {
    auto s = blank(64);
    polygon(s, {{16, 16}, {176, 16}, {176, 176}, {16, 176}});
    encode(s);
    const auto before = encode_cel(s.document);
    std::stop_source stop;
    stop.request_stop();
    bool cancelled = false;
    try {
        (void)apply(s, stop.get_token());
    } catch (const std::exception&) {
        cancelled = true;
    }
    check(cancelled && encode_cel(s.document) == before,
          "pre-cancel never publishes a partially normalized scratch candidate");
    polygon(s, {{16, 16}, {176, 16}, {176, 176}, {16, 176}});
    s.archive.base.lines[1].index = 3;
    for (auto& m : s.archive.base.models)
        if (m.value.line == 1)
            m.value.line = 3;
    s.lines[1] = 3;
    s.archive.base.high_water[5] = 3;
    encode(s);
    const auto noncontiguous = encode_cel(s.document);
    bool rejected = false;
    try {
        (void)apply(s);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && encode_cel(s.document) == noncontiguous,
          "noncontiguous LC records reject before the native seed stride can consume another identity");
}
}  // namespace
int main() {
    try {
        disjoint_cases();
        nested_cases();
        self_cross_cases();
        peer_cross_cases();
        sampled_cases();
        coincident_cases();
        duplicate_cases();
        live_reuse_cases();
        failure_cases();
        std::cout << checks << " mask Region checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
