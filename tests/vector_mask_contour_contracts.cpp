#include "../src/vector/geometry/vector_mask_contour.hpp"
#include <iostream>

namespace {
using namespace retas;
using namespace retas::vector_probe_detail;
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
vector_mask_detail::ContourGraph run(const Scope& scope) {
    std::uint64_t work{}, storage{};
    return vector_mask_detail::trace(scope, storage, {work, {}});
}
vector_mask_detail::ContourGraph run(const Scope& scope, vector_mask_detail::ContourProfile profile) {
    std::uint64_t work{}, storage{};
    return vector_mask_detail::trace(scope, storage, {work, {}}, profile);
}
void rectangle_cases() {
    const auto g = run(Scope::rectangle({128, 96, 256, 224}));
    check(g.rectangle && g.graph.vertices.size() == 4 && g.graph.models.size() == 4 && g.graph.subcurves.size() == 4 &&
              g.graph.lines.empty(),
          "rectangle staging emits four direct Border MCs without an artificial LC");
    const std::array<VectorFaceVertex, 4> points{{{128, 96}, {256, 96}, {256, 224}, {128, 224}}};
    for (int i = 0; i < 4; ++i) {
        const auto& v = g.graph.vertices[std::size_t(i)].value;
        const auto& s = g.graph.subcurves[std::size_t(i)].value;
        const auto& m = g.graph.models[std::size_t(i)].value;
        check(v.x == points[std::size_t(i)].x && v.y == points[std::size_t(i)].y && s.vertex_a == i &&
                  s.vertex_b == (i + 1) % 4 && m.flags == 3 && m.line == -1 && m.subcurves == std::vector<int>{i},
              "5CE0C0 rectangle retains native clockwise order, shared closure identities and fixed linear flags");
    }
    check(g.bounds == VectorBounds{128, 96, 257, 225} && g.graph.high_water == std::array<int, 6>{3, -1, 3, 3, -1, -1},
          "rectangle center caches include both endpoint integer pixels and sparse pool H");
    const auto negative = run(Scope::rectangle({-6, -9, -1, -2}));
    const std::array<VectorFaceVertex, 4> expected{{{-5, -8}, {-1, -8}, {-1, -2}, {-5, -2}}};
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const auto& v = negative.graph.vertices.at(i).value;
        check(v.x == expected[i].x && v.y == expected[i].y, "negative odd rectangle center truncates toward zero");
    }
}
void small_mask_cases() {
    for (int type = 0; type < 4; ++type) {
        BinaryMask mask(32, 24);
        mask.set(4, 5);
        if (type == 1)
            mask.set(5, 5);
        if (type == 2)
            mask.set(5, 6);
        if (type == 3)
            for (int y = 5; y < 9; ++y)
                for (int x = 4; x < 8; ++x)
                    mask.set(x, y);
        std::uint64_t work{};
        const auto scope = Scope::masked(mask, 16, {0, 0}, {}, {work, {}});
        const auto g = run(scope);
        check(!g.rectangle && g.graph.vertices.empty() && g.graph.models.empty() && g.graph.subcurves.empty() &&
                  g.graph.lines.empty(),
              "native32/200 sampling does not turn a terminal seed duplicate or a tiny contour into pixel rectangles");
        check(mask.test(4, 5) && mask.extent({0, 0, 32, 24}) == scope.mask_bounds,
              "visited2bit work borrows and preserves the original1bit input");
    }
    BinaryMask empty(32, 24);
    empty.materialize_block(0, 0);
    std::uint64_t work{};
    check(run(Scope::masked(empty, 16, {0, 0}, {}, {work, {}})).graph.models.empty(),
          "allocated zero bits yield no contour");
}
void failure_cases() {
    std::uint64_t work{}, storage{};
    std::stop_source stopped;
    stopped.request_stop();
    bool cancelled = false;
    try {
        (void)vector_mask_detail::trace(Scope::rectangle({0, 0, 128, 128}), storage, {work, stopped.get_token()});
    } catch (const std::exception&) {
        cancelled = true;
    }
    check(cancelled, "native contour staging respects cancellation before graph publication");
    BinaryMask mask(1024, 1024);
    mask.set(0, 0);
    mask.set(1023, 1023);
    work = 0;
    const auto scope = Scope::masked(mask, 16, {0, 0}, {}, {work, {}});
    storage = std::uint64_t(PTRDIFF_MAX);
    bool bounded = false;
    try {
        (void)vector_mask_detail::trace(scope, storage, {work, {}});
    } catch (const std::length_error&) {
        bounded = true;
    }
    check(bounded && mask.test(0, 0) && mask.test(1023, 1023),
          "2bit contour allocation rejects exhausted aggregate storage before changing mask bits");
}
void sampled_curve_cases() {
    // Independent ASM-derived primitive literals:5C73B0→5CA0A0→5CC690.
    // In particular the7x7 mask produces three curved MCs, not four corners.
    BinaryMask mask(9, 9);
    for (int y = 1; y < 8; ++y)
        for (int x = 1; x < 8; ++x)
            mask.set(x, y);
    std::uint64_t work{};
    const auto scope = Scope::masked(mask, 16, {0, 0}, {}, {work, {}});
    const auto g = run(scope);
    const auto& a = g.graph;
    check(a.vertices.size() == 4 && a.models.size() == 3 && a.subcurves.size() == 3 && a.lines.size() == 1,
          "native32/2007x7 materializes three MCs from selected sample packets");
    const std::array<VectorFaceVertex, 4> points{{{16, 16}, {112, 104}, {24, 112}, {16, 16}}};
    const std::array<VectorFaceVertex, 3> controls{{{104, 16}, {68, 108}, {20, 64}}};
    for (int i = 0; i < 4; ++i)
        check(a.vertices[std::size_t(i)].value.x == points[std::size_t(i)].x &&
                  a.vertices[std::size_t(i)].value.y == points[std::size_t(i)].y,
              "sampler Vertex allocation retains independently derived raw integer points");
    for (int i = 0; i < 3; ++i) {
        const auto& s = a.subcurves[std::size_t(i)].value;
        const auto& m = a.models[std::size_t(i)].value;
        check(
            s.vertex_a == i && s.vertex_b == i + 1 && s.control_x == controls[std::size_t(i)].x &&
                s.control_y == controls[std::size_t(i)].y && s.model == i && m.flags == 2 && m.line == 0 &&
                m.subcurves == std::vector<int>{i},
            "native packet-window transitions preserve quadratic controls and MC boundaries even for straight-looking spans");
    }
    check(
        a.vertices.front().index != a.vertices.back().index &&
            a.lines[0].value.archived_bounds == VectorBounds{16, 16, 113, 113} &&
            a.high_water == std::array<int, 6>{3, -1, 2, 2, -1, 0},
        "intermediate sampler retains separate seed/end identities for downstream converter and complete cache/pool literals");
    BinaryMask tiled(272, 17);
    for (int y = 9; y < 16; ++y)
        for (int x = 1; x < 8; ++x)
            tiled.set(x, y);
    for (int y = 1; y < 8; ++y)
        for (int x = 257; x < 264; ++x)
            tiled.set(x, y);
    work = 0;
    const auto ordered = run(Scope::masked(tiled, 16, {0, 0}, {}, {work, {}}));
    check(ordered.graph.lines.size() == 2 && ordered.graph.vertices[0].value.x == 16 &&
              ordered.graph.vertices[0].value.y == 144 && ordered.graph.vertices[4].value.x == 4112 &&
              ordered.graph.vertices[4].value.y == 16,
          "native256tile enumeration discovers left tile lower contour before right tile upper contour");
}
void donut_cases() {
    BinaryMask mask(13, 13);
    for (int y = 1; y < 12; ++y)
        for (int x = 1; x < 12; ++x)
            if (x < 4 || x > 8 || y < 4 || y > 8)
                mask.set(x, y);
    std::uint64_t work{};
    const auto g = run(Scope::masked(mask, 16, {0, 0}, {}, {work, {}}));
    const auto& a = g.graph;
    check(a.vertices.size() == 9 && a.subcurves.size() == 7 && a.models.size() == 4 && a.lines.size() == 2,
          "independent native donut literal yields one four-SC outer MC and three inner MCs before Region conversion");
    const std::array<VectorFaceVertex, 9> points{
        {{16, 16}, {156, 52}, {176, 128}, {116, 172}, {16, 16}, {144, 64}, {56, 56}, {56, 136}, {144, 64}}};
    const std::array<VectorFaceVertex, 7> controls{
        {{136, 16}, {176, 88}, {176, 168}, {56, 176}, {100, 60}, {56, 96}, {136, 136}}};
    const std::array<int, 7> left{{0, 1, 2, 3, 5, 6, 7}}, right{{1, 2, 3, 4, 6, 7, 8}}, owners{{0, 0, 0, 0, 1, 2, 3}};
    for (std::size_t i = 0; i < points.size(); ++i)
        check(a.vertices[i].value.x == points[i].x && a.vertices[i].value.y == points[i].y,
              "donut walker retains native outer and inner integer point order and separate closure identities");
    for (std::size_t i = 0; i < controls.size(); ++i) {
        const auto& s = a.subcurves[i].value;
        check(s.vertex_a == left[i] && s.vertex_b == right[i] && s.control_x == controls[i].x &&
                  s.control_y == controls[i].y && s.model == owners[i],
              "donut packet kernel preserves exact controls and native continuation/reset MC grouping");
    }
    bool members = a.lines[0].value.members.size() == 1 && a.lines[1].value.members.size() == 3;
    if (members) {
        members = a.lines[0].value.members[0].model == 0 && a.lines[0].value.members[0].selector == 1;
        for (int i = 0; i < 3; ++i)
            members &= a.lines[1].value.members[std::size_t(i)].model == i + 1 &&
                       a.lines[1].value.members[std::size_t(i)].selector == 1;
    }
    check(a.models[0].value.subcurves == std::vector<int>{0, 1, 2, 3} &&
              a.models[1].value.subcurves == std::vector<int>{4} &&
              a.models[2].value.subcurves == std::vector<int>{5} &&
              a.models[3].value.subcurves == std::vector<int>{6} && members,
          "donut native physical LC and MC memberships preserve independent fixture grouping");
    check(mask.test(1, 1) && mask.test(9, 4) && !mask.test(4, 4) && !mask.test(8, 8),
          "mutable black-to-white hole discovery preserves borrowed input bits");
}
VectorLineArchive outline7_literal() {
    // Independent8/50,forward4 oracle: selected serials0,6,12,18,26.
    // Three new MCs; no scales/CPs; closure coordinates share no identity.
    VectorLineArchive a;
    a.high_water = {3, -1, 2, 2, -1, 0};
    a.vertices = {{0, {4, 4, {0}}, {}}, {1, {28, 26, {0, 1}}, {}}, {2, {6, 28, {1, 2}}, {}}, {3, {4, 4, {2}}, {}}};
    a.subcurves = {{0, {0, 1, 26, 4, 0, {}}, {}}, {1, {1, 2, 17, 27, 1, {}}, {}}, {2, {2, 3, 5, 16, 2, {}}, {}}};
    const std::array<VectorBounds, 3> boxes{{{4, 4, 29, 27}, {6, 26, 29, 29}, {4, 4, 7, 29}}};
    for (int i = 0; i < 3; ++i) {
        VectorModelCurve m;
        m.subcurves = {i};
        m.flags = 2;
        m.line = 0;
        m.targets = {-1, -1};
        m.crosspoints = {-1, -1};
        const auto b = boxes[std::size_t(i)];
        m.scalars = {b.left, b.top, b.right, b.bottom, b.left, b.top, b.right, b.bottom};
        a.models.push_back({i, m, {}});
    }
    a.lines = {{0, {{{0, 1}, {1, 1}, {2, 1}}, 0, 0xffff000000000000ull, {4, 4, 29, 29}}, {}}};
    return a;
}
void outline_profile_cases() {
    using vector_mask_detail::ContourProfile;
    BinaryMask mask(9, 9);
    for (int y = 1; y < 8; ++y)
        for (int x = 1; x < 8; ++x)
            mask.set(x, y);
    std::uint64_t work{};
    const auto scope = Scope::masked(mask, 4, {0, 0}, {}, {work, {}});
    const auto g = run(scope, ContourProfile::PolylineOutline);
    const auto expected = outline7_literal();
    check(
        encode_vector_line_archive(g.graph) == encode_vector_line_archive(expected),
        "complete8/50 forward4 intermediate graph matches independent native packet, control, owner, cache and six-pool literals");
    check(g.vertices == std::vector<int>{0, 1, 2, 3} && g.models == std::vector<int>{0, 1, 2} &&
              g.lines == std::vector<int>{0} && g.bounds == VectorBounds{4, 4, 29, 29} && !g.rectangle,
          "outline8/50 retains separate seed/end identities and native intermediate topology ownership");
    check(mask.test(1, 1) && mask.test(7, 7) && !mask.test(0, 0),
          "native4x outline tracing preserves the borrowed1bit source mask");
    work = 0;
    const auto default_scope = Scope::masked(mask, 16, {0, 0}, {}, {work, {}});
    const auto implicit = run(default_scope), explicit_default = run(default_scope, ContourProfile::FaceColor);
    auto default_literal = expected;
    for (auto& v : default_literal.vertices) {
        v.value.x *= 4;
        v.value.y *= 4;
    }
    for (auto& sc : default_literal.subcurves) {
        sc.value.control_x *= 4;
        sc.value.control_y *= 4;
    }
    for (auto& m : default_literal.models)
        for (int i = 0; i < 8; ++i)
            m.value.scalars[std::size_t(i)] =
                (i % 4 < 2 ? m.value.scalars[std::size_t(i)] * 4 : (m.value.scalars[std::size_t(i)] - 1) * 4 + 1);
    default_literal.lines[0].value.archived_bounds = {16, 16, 113, 113};
    check(
        encode_vector_line_archive(implicit.graph) == encode_vector_line_archive(default_literal) &&
            encode_vector_line_archive(explicit_default.graph) == encode_vector_line_archive(default_literal),
        "existing3argument trace and explicit32/200 remain byte exact against complete independently derived default graph");
    check(run(scope).graph.models.empty(), "default32/200 is not silently replaced by outline8/50 on the same4x mask");
    BinaryMask small(6, 6);
    for (int y = 1; y < 5; ++y)
        for (int x = 1; x < 5; ++x)
            small.set(x, y);
    work = 0;
    const auto tiny = run(Scope::masked(small, 4, {0, 0}, {}, {work, {}}), ContourProfile::PolylineOutline);
    VectorLineArchive empty;
    empty.high_water.fill(-1);
    check(encode_vector_line_archive(tiny.graph) == encode_vector_line_archive(empty) && tiny.lines.empty(),
          "8/50 four-pixel square atforward4 keeps terminal duplicate suppression and deletes its empty LC");
    work = 0;
    const auto dense = run(Scope::masked(small, 16, {0, 0}, {}, {work, {}}), ContourProfile::PolylineOutline);
    const std::array<VectorFaceVertex, 4> points{{{16, 16}, {64, 56}, {24, 64}, {16, 16}}};
    const std::array<VectorFaceVertex, 3> controls{{{56, 16}, {44, 60}, {20, 40}}};
    bool literal =
        dense.graph.vertices.size() == 4 && dense.graph.models.size() == 3 && dense.graph.subcurves.size() == 3;
    if (literal) {
        for (std::size_t i = 0; i < points.size(); ++i)
            literal &= dense.graph.vertices[i].value.x == points[i].x && dense.graph.vertices[i].value.y == points[i].y;
        for (std::size_t i = 0; i < controls.size(); ++i)
            literal &= dense.graph.subcurves[i].value.control_x == controls[i].x &&
                       dense.graph.subcurves[i].value.control_y == controls[i].y;
    }
    check(
        literal,
        "outline accuracy8 changes selection and materializes the independently derived4x4forward16 three-MC contour");
    check(
        encode_vector_line_archive(run(Scope::rectangle({128, 96, 256, 224}), ContourProfile::PolylineOutline).graph) ==
            encode_vector_line_archive(run(Scope::rectangle({128, 96, 256, 224})).graph),
        "5C95E0 rectangle branch ignores sampling accuracy and retains exact default Border geometry");
}
void outline_failure_cases() {
    using vector_mask_detail::ContourProfile;
    BinaryMask mask(9, 9);
    for (int y = 1; y < 8; ++y)
        for (int x = 1; x < 8; ++x)
            mask.set(x, y);
    std::uint64_t work{}, storage{};
    const auto scope = Scope::masked(mask, 4, {0, 0}, {}, {work, {}});
    for (int mode = 0; mode < 4; ++mode) {
        work = mode == 0 ? UINT64_MAX : 0;
        storage = mode == 1 ? std::uint64_t(PTRDIFF_MAX) : 0;
        std::stop_source stop;
        if (mode == 2)
            stop.request_stop();
        bool rejected{};
        try {
            (void)vector_mask_detail::trace(scope, storage, {work, stop.get_token()},
                                            mode == 3 ? static_cast<ContourProfile>(99)
                                                      : ContourProfile::PolylineOutline);
        } catch (const std::exception&) {
            rejected = true;
        }
        check(rejected && mask.test(1, 1) && mask.test(7, 7) && !mask.test(0, 0),
              "outline8/50 work/storage/cancel/unknown-profile rejects atomically without modifying the borrowed mask");
    }
    work = storage = 0;
    const auto outside = Scope::masked(mask, 4, {1000000000, 0}, {}, {work, {}});
    bool bounded{};
    try {
        (void)vector_mask_detail::trace(outside, storage, {work, {}}, ContourProfile::PolylineOutline);
    } catch (const std::invalid_argument&) {
        bounded = true;
    }
    check(bounded && mask.test(1, 1),
          "raw-domain admission rejects large mapped packets before integer square and corner arithmetic");
    BinaryMask many(272, 272);
    for (int oy = 1; oy + 7 < 272; oy += 9)
        for (int ox = 1; ox + 7 < 272; ox += 9)
            for (int y = oy; y < oy + 7; ++y)
                for (int x = ox; x < ox + 7; ++x)
                    many.set(x, y);
    work = storage = 0;
    const auto large = Scope::masked(many, 4, {0, 0}, {}, {work, {}});
    const auto islands = vector_mask_detail::trace(large, storage, {work, {}}, ContourProfile::PolylineOutline);
    check(islands.graph.lines.size() == 30 * 30 && many.test(1, 1) && many.test(262, 262),
          "outline8/50 returns every independent island and keeps the input bits intact");
}
void outline_packet_cap_cases() {
    using vector_mask_detail::ContourProfile;
    // Independent5CCD20 literals:55pixels produce111 raw packets and only
    // serial0/110;101pixels produce203 packets and serial0/199/202.
    BinaryMask short_line(58, 3);
    for (int x = 1; x < 56; ++x)
        short_line.set(x, 1);
    std::uint64_t work{};
    const auto short_graph = run(Scope::masked(short_line, 4, {0, 0}, {}, {work, {}}), ContourProfile::PolylineOutline);
    VectorLineArchive empty;
    empty.high_water.fill(-1);
    check(encode_vector_line_archive(short_graph.graph) == encode_vector_line_archive(empty),
          "111packet outline remains below native200 pending cap despite maxperpendicular50 and emits no primitive");
    BinaryMask long_line(104, 3);
    for (int x = 1; x < 102; ++x)
        long_line.set(x, 1);
    work = 0;
    const auto g = run(Scope::masked(long_line, 4, {0, 0}, {}, {work, {}}), ContourProfile::PolylineOutline);
    VectorLineArchive expected;
    expected.high_water = {2, -1, 1, 1, -1, 0};
    expected.vertices = {{0, {4, 4, {0}}, {}}, {1, {10, 4, {0, 1}}, {}}, {2, {4, 4, {1}}, {}}};
    expected.subcurves = {{0, {0, 1, 7, 4, 0, {}}, {}}, {1, {1, 2, 7, 4, 1, {}}, {}}};
    for (int i = 0; i < 2; ++i) {
        VectorModelCurve m;
        m.subcurves = {i};
        m.flags = 2;
        m.line = 0;
        m.targets = {-1, -1};
        m.crosspoints = {-1, -1};
        m.scalars = {4, 4, 11, 5, 4, 4, 11, 5};
        expected.models.push_back({i, m, {}});
    }
    expected.lines = {{0, {{{0, 1}, {1, 1}}, 0, 0xffff000000000000ull, {4, 4, 11, 5}}, {}}};
    check(
        encode_vector_line_archive(g.graph) == encode_vector_line_archive(expected) &&
            g.bounds == VectorBounds{4, 4, 11, 5},
        "fixed200th pending packet emits exactly two newMC line primitives with independent complete graph and cache literals");
    check(short_line.test(55, 1) && long_line.test(101, 1), "pending-cap flush never modifies source1bit masks");
}
}  // namespace
int main() {
    try {
        rectangle_cases();
        small_mask_cases();
        sampled_curve_cases();
        donut_cases();
        failure_cases();
        outline_profile_cases();
        outline_failure_cases();
        outline_packet_cap_cases();
        std::cout << checks << " mask contour checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
