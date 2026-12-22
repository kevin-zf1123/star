#include "vector_load_expectations.hpp"
#include "vector_mixed_hole_fixture.hpp"
#include "retas/vector_clear_menu.hpp"
#include <iostream>
#include <functional>

namespace {
using namespace retas;
using namespace mixed_hole_fixture;
std::size_t checks{};
void check(bool yes, const char* why) {
    ++checks;
    if (!yes)
        throw std::runtime_error(why);
}
VectorFaceGeometry projected(const Scene& s) {
    return project_vector_paint_plane(s.archive, s.document.layers[0], 1).faces[0].geometry;
}
void positive() {
    for (int depth : {32, 64})
        for (int rotation : {0, 1, 5}) {
            auto s = scene(depth);
            auto& walk = value(s.archive.loops, 1).members;
            std::rotate(walk.begin(), walk.begin() + rotation, walk.end());
            publish(s);
            const auto wire = encode_cel(s.document), raw = s.document.layers[0].specific;
            const auto face = projected(s);
            check(face.holes.size() == 1 && face.loops[face.holes[0]].members.size() == 11,
                  "mixed tree retains entire doubled hole walk");
            check(!s.document.has_unrendered_content(), "normal mixed owner consumer admits rooted linear tree");
            check(!vector_face_region_contains(face, {64, 112}) && vector_face_region_contains(face, {80, 120}) &&
                      !vector_face_region_contains(face, {112, 128}),
                  "original Region query retains antenna boundary and real hole answers");
            auto image = s.document.composite(depth);
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < 16; ++x) {
                    const auto wanted = x >= 2 && x < 14 && y >= 2 && y < 14 && !(x >= 6 && x < 9 && y >= 6 && y < 9)
                                            ? Pixel::rgba8(255, 0, 0)
                                            : Pixel{};
                    check(image.pixel(x, y) == wanted, "all AA2 pixels match independent axis-aligned ring");
                }
            check(encode_cel(s.document) == wire && s.document.layers[0].specific == raw,
                  "certification and rendering preserve every raw source byte");
            const auto reopened = decode_cel(wire);
            check(encode_cel(reopened) == retas_test::load_expectation::file(wire) &&
                      !reopened.has_unrendered_content() && reopened.composite(depth).same_pixels(image),
                  "complete mixed CEL and RGBA reopen");
        }
}
void rejection(const std::function<void(Scene&)>& change, const char* why) {
    auto s = scene(32);
    change(s);
    publish(s);
    const auto bytes = encode_cel(s.document);
    bool refused = false;
    try {
        (void)projected(s);
    } catch (const std::invalid_argument&) {
        refused = true;
    }
    check(refused, why);
    check(!s.document.has_unrendered_content() &&
              encode_cel(decode_cel(bytes)) == retas_test::load_expectation::file(bytes),
          "geometry outside the optional certificate retains exact CEL and is admitted by the native consumer");
    const auto image = s.document.composite();
    check(decode_cel(bytes).composite().same_pixels(image),
          "native mixed walk retains complete RGBA through CEL reopen");
}
void negative() {
    rejection(
        [](Scene& s) {
            value(s.archive.base.vertices, 10).x = 64;
            value(s.archive.base.vertices, 10).y = 144;
        },
        "different leaf identities at equal coordinates reject");
    rejection(
        [](Scene& s) {
            value(s.archive.base.vertices, 10).x = 64;
            value(s.archive.base.vertices, 10).y = 128;
        },
        "positive collinear branch overlap rejects");
    rejection([](Scene& s) { value(s.archive.base.vertices, 9).x = 112; }, "branch entering its own real hole rejects");
    rejection([](Scene& s) { value(s.archive.base.vertices, 10).x = 16; }, "branch crossing outer boundary rejects");
    rejection([](Scene& s) { value(s.archive.base.vertices, 10).x = 32; }, "branch touching outer boundary rejects");
    rejection(
        [](Scene& s) {
            value(s.archive.base.vertices, 10).x = 96;
            value(s.archive.base.vertices, 10).y = 96;
        },
        "coordinate-only contact at another boundary identity rejects");
    rejection(
        [](Scene& s) {
            auto& sc = value(s.archive.base.subcurves, 10);
            value(s.archive.base.vertices, 10).subcurves.clear();
            value(s.archive.base.vertices, 8).subcurves.push_back(10);
            sc.vertex_b = 8;
            value(s.archive.loops, 1).members = {{9, 1}, {10, 1}, {10, 0}, {11, 1}, {11, 0}, {9, 0},
                                                 {4, 1}, {5, 1},  {6, 1},  {7, 1},  {8, 1}};
        },
        "same internal component rooted twice rejects");
    rejection(
        [](Scene& s) {
            value(s.archive.base.models, 10).flags &= ~1u;
            value(s.archive.base.subcurves, 10).control_x = 64;
            value(s.archive.base.subcurves, 10).control_y = 96;
        },
        "quadratic mixed branch stays outside narrow certificate");
    rejection(
        [](Scene& s) {
            value(s.archive.base.vertices, 10).x = 64;
            value(s.archive.base.vertices, 10).y = 112;
        },
        "collapsed branch rejects");
    rejection(
        [](Scene& s) {
            value(s.archive.base.vertices, 10).x = 144;
            value(s.archive.base.vertices, 10).y = 160;
        },
        "nonroot branch crosses the hole boundary rejects");
}
void curved_boundary() {
    for (int depth : {32, 64}) {
        auto s = scene(depth);
        value(s.archive.base.models, 4).flags &= ~1u;
        auto& sc = value(s.archive.base.subcurves, 4);
        sc.control_x = 96;
        sc.control_y = 128;
        publish(s);
        check(!s.document.has_unrendered_content(),
              "certified monotone quadratic boundary retains linear attached arms");
        auto im = s.document.composite(depth);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x) {
                const bool fill = x >= 2 && x < 14 && y >= 2 && y < 14 && !(x >= 6 && x < 9 && y >= 6 && y < 9);
                check(im.pixel(x, y) == (fill ? Pixel::rgba8(255, 0, 0) : Pixel{}),
                      "monotone quadratic boundary all AA2 ring pixels");
            }
        const auto bytes = encode_cel(s.document);
        check(encode_cel(decode_cel(bytes)) == retas_test::load_expectation::file(bytes),
              "quadratic boundary and opaque members reopen unchanged");
    }
    rejection(
        [](Scene& s) {
            value(s.archive.base.models, 4).flags &= ~1u;
            auto& sc = value(s.archive.base.subcurves, 4);
            sc.control_x = 32;
            sc.control_y = 128;
        },
        "quadratic boundary crossing a retained arm rejects exact curve certificate");
}
void other_holes() {
    for (int depth : {32, 64}) {
        auto s = scene(depth);
        second_hole(s, false);
        publish(s);
        check(!s.document.has_unrendered_content(), "rooted tree and independent disjoint real hole admit together");
        auto image = s.document.composite(depth);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x) {
                const bool fill = x >= 2 && x < 14 && y >= 2 && y < 14 && !(x >= 6 && x < 9 && y >= 6 && y < 9) &&
                                  !(x >= 3 && x < 5 && y == 3);
                check(image.pixel(x, y) == (fill ? Pixel::rgba8(255, 0, 0) : Pixel{}),
                      "independent two-hole complete AA2 pixels");
            }
    }
    rejection([](Scene& s) { second_hole(s, true); }, "attached tree touching another hole rejects");
}
void cycles_and_budget() {
    rejection(
        [](Scene& s) {
            auto& a = s.archive;
            a.base.vertices.push_back({12, {112, 112, {12}}, {}});
            a.border.vertices.push_back(12);
            value(a.base.vertices, 4).subcurves.push_back(12);
            VectorSubcurve sc;
            sc.vertex_a = 4;
            sc.vertex_b = 12;
            sc.model = 12;
            a.base.subcurves.push_back({12, sc, {}});
            auto m = value(a.base.models, 9);
            m.subcurves = {12};
            a.base.models.push_back({12, m, {}});
            a.border.models.push_back(12);
            auto& walk = value(a.loops, 1).members;
            walk.insert(walk.begin(), {{12, 1}, {12, 0}});
            a.base.high_water[0] = a.base.high_water[2] = a.base.high_water[3] = 12;
        },
        "one outward arm cannot certify another inward arm at the same root");
    rejection(
        [](Scene& s) {
            auto& a = s.archive;
            VectorSubcurve sc;
            sc.vertex_a = 10;
            sc.vertex_b = 11;
            sc.model = 12;
            a.base.subcurves.push_back({12, sc, {}});
            auto m = value(a.base.models, 9);
            m.subcurves = {12};
            a.base.models.push_back({12, m, {}});
            value(a.base.vertices, 10).subcurves.push_back(12);
            value(a.base.vertices, 11).subcurves.push_back(12);
            a.border.models.push_back(12);
            a.base.high_water[2] = a.base.high_water[3] = 12;
            value(a.loops, 1).members = {{9, 1}, {10, 1}, {12, 1}, {11, 0}, {11, 1}, {12, 0}, {10, 0},
                                         {9, 0}, {4, 1},  {5, 1},  {6, 1},  {7, 1},  {8, 1}};
        },
        "identity-closed attached internal cycle rejects despite paired lanes");
    auto s = scene(32, true);
    auto& a = s.archive;
    constexpr int count = 5000;
    a.base.vertices.resize(8);
    a.base.models.resize(8);
    a.base.subcurves.resize(8);
    a.border.vertices.resize(8);
    a.border.models.resize(8);
    value(a.base.vertices, 4).subcurves = {4, 7, 8};
    std::vector<VectorLineMember> walk;
    for (int i = 0; i < count; ++i) {
        const int id = 8 + i, va = i ? 7 + i : 4, vb = 8 + i;
        VectorVertex v;
        v.x = 8191 - i;
        v.y = 8191 - i;
        v.subcurves = {id};
        if (i + 1 < count)
            v.subcurves.push_back(id + 1);
        a.base.vertices.push_back({vb, v, {}});
        a.border.vertices.push_back(vb);
        VectorSubcurve sc;
        sc.vertex_a = va;
        sc.vertex_b = vb;
        sc.model = id;
        a.base.subcurves.push_back({id, sc, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.subcurves = {id};
        m.targets = {1, 1};
        m.crosspoints = {-1, -1};
        a.base.models.push_back({id, m, {}});
        a.border.models.push_back(id);
        walk.push_back({id, 1});
    }
    for (int i = count - 1; i >= 0; --i)
        walk.push_back({8 + i, 0});
    for (int i = 4; i < 8; ++i)
        walk.push_back({i, 1});
    value(a.loops, 1).members = walk;
    a.base.high_water[0] = a.base.high_water[2] = a.base.high_water[3] = count + 7;
    publish(s);
    const auto wire = encode_cel(s.document);
    const auto face = projected(s);
    check(face.holes.size() == 1 && face.loops.at(face.holes.front()).members.size() == walk.size(),
          "projection preserves the doubled tree on the hole walk");
    check(!vector_face_region_contains(face, {8400, 8400}) && vector_face_region_contains(face, {100, 200}) &&
              encode_cel(s.document) == wire,
          "tree certification preserves hole containment and source bytes");
}

void no_point() {
    for (int depth : {32, 64}) {
        auto s = scene(depth, true);
        const auto wire = encode_cel(s.document);
        check(!s.document.has_unrendered_content(), "large rooted rod passes consumer admission");
        const auto image = s.document.composite(depth);
        for (int y = 0; y < 512; ++y)
            for (int x = 0; x < 512; ++x)
                check(image.pixel(x, y) == (x < 256 && y < 256 ? Pixel{} : Pixel::rgba8(255, 0, 0)),
                      "NoPoint block preserves native antenna center boundary predicate");
        for (auto p : std::array<std::array<int, 2>, 4>{{{128, 128}, {255, 255}, {300, 128}, {300, 300}}})
            check(s.document.composite_pixel(p[0], p[1]) == image.pixel(p[0], p[1]),
                  "single-pixel query shares native NoPoint physical block");
        const auto reopened = decode_cel(wire);
        check(encode_cel(reopened) == retas_test::load_expectation::file(wire) &&
                  reopened.composite(depth).same_pixels(image),
              "NoPoint mixed graph complete CEL RGBA reopens");
    }
}
void actual_joint() {
    for (int depth : {32, 64})
        for (unsigned flags : {0x301u, 0x305u, 0x311u, 0x315u}) {
            auto d = decode_cel(combined_clear_middle_fixture::source(depth));
            d.layers[0].planes[1].common.flags[2] = 1;
            const auto out = apply_vector_clear_menu(d, {flags, true}, rectangle_selection({6, 5, 2, 2}, {}, {16, 16}));
            check(out.handled && out.performed && out.erased_faces == 2 && !out.erased_lines,
                  "actual joint Face and Pure spatial output passes unchanged consumer admission");
            check(!d.has_unrendered_content() && d.composite(depth).pixel(7, 6) == Pixel{} &&
                      d.composite(depth).pixel(3, 3) == Pixel::rgba8(255, 0, 0),
                  "actual joint real hole interior and retained red exterior");
            const auto wire = encode_cel(d);
            auto reopened = decode_cel(wire);
            check(encode_cel(reopened) == retas_test::load_expectation::file(wire) &&
                      !reopened.has_unrendered_content() && reopened.composite(depth).same_pixels(d.composite(depth)),
                  "actual joint complete output saves and reopens");
        }
}
}  // namespace
int main() {
    try {
        positive();
        negative();
        curved_boundary();
        other_holes();
        cycles_and_budget();
        no_point();
        actual_joint();
        std::cout << "PASS " << checks << " mixed hole checks\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << " checks=" << checks << '\n';
        return 1;
    }
}
