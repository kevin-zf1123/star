#include "vector_load_expectations.hpp"
#define RETAS_VECTOR_HOLE_LIBRARY
#include "vector_zero_area_line_hole_contracts.cpp"

namespace {
void native_pixels(Scene scene, const std::function<Pixel(int, int)>& expected) {
    publish(scene);
    const auto wire = encode_cel(scene.document), specific = scene.document.layers[0].specific;
    const auto native = vector_archive_detail::project_native_paint_faces(scene.archive, scene.document.layers[0]);
    check(native[0].faces.size() == 1, "native production projection retains its one actual Face");
    check(!scene.document.has_unrendered_content(), "complex native Face is admitted by actual Document consumer");
    const auto image = scene.document.composite(scene.document.layers[0].common.depth);
    check(every_pixel(image, expected), "complete native Face RGBA equals independent geometric/block literal");
    for (auto q : std::array<std::array<int, 2>, 6>{{{0, 0}, {7, 7}, {15, 15}, {31, 20}, {255, 255}, {300, 300}}})
        if (q[0] < image.width && q[1] < image.height)
            check(scene.document.composite_pixel(q[0], q[1]) == scene.document.composite(32).pixel(q[0], q[1]),
                  "single-pixel publication retains the complete physical block program");
    check(scene.document.layers[0].specific == specific && encode_vector_paint_archive(scene.archive) == specific &&
              encode_cel(scene.document) == wire,
          "native traversal leaves selectors caches suffixes and complete CEL unchanged");
    const auto reopened = decode_cel(wire);
    check(encode_cel(reopened) == retas_test::load_expectation::file(wire) &&
              reopened.composite(image.depth).same_pixels(image),
          "complete complex CEL reopens with identical wire and full RGBA");
}
void internal_native_walks() {
    for (int depth : {32, 64})
        for (unsigned family : {0x21200000u, 0x20800000u})
            for (int kind : {1, 2, 4})
                for (int shape = 0; shape < 9; ++shape) {
                    auto scene = box_scene(depth, 0, 0, 640, 480, 64);
                    scene.document.layers[0].family = family;
                    const std::array<VectorFaceVertex, 4> points =
                        shape == 0   ? std::array<VectorFaceVertex, 4>{{{128, 128}, {256, 128}, {256, 256}, {384, 128}}}
                        : shape == 1 ? std::array<VectorFaceVertex, 4>{{{128, 128}, {256, 128}, {256, 256}, {128, 128}}}
                        : shape == 2 ? std::array<VectorFaceVertex, 4>{{{128, 128}, {320, 320}, {128, 320}, {320, 128}}}
                        : shape == 3 ? std::array<VectorFaceVertex, 4>{{{128, 128}, {320, 128}, {192, 128}, {256, 128}}}
                        : shape == 4
                            ? std::array<VectorFaceVertex, 4>{{{128, 128}, {256, 128}, {256, 256}, {256, 128}}}
                            : std::array<VectorFaceVertex, 4>{{{128, 128}, {256, 128}, {256, 256}, {384, 128}}};
                    const std::array<VectorFaceVertex, 3> controls{{{192, 96}, {288, 192}, {320, 320}}};
                    const int loop = add_internal(scene, points, shape == 0, controls);
                    if (shape == 0) {
                        value(scene.archive.base.subcurves, 6).vertex_a = 5;
                        value(scene.archive.base.vertices, 6).subcurves = {5};
                        value(scene.archive.base.vertices, 5).subcurves.push_back(6);
                        value(scene.archive.loops, loop).members = {{4, 1}, {5, 1}, {5, 0}, {6, 1}, {6, 0}, {4, 0}};
                    }
                    if (shape == 1) {
                        value(scene.archive.base.subcurves, 6).vertex_b = 4;
                        value(scene.archive.base.vertices, 4).subcurves.push_back(6);
                        scene.archive.base.vertices.pop_back();
                        scene.archive.border.vertices.pop_back();
                    }
                    if (shape == 5)
                        for (auto& v : scene.archive.base.vertices)
                            if (v.index >= 4)
                                v.value.x += 700;
                    if (shape == 6)
                        value(scene.archive.base.vertices, 7).x = 800;
                    if (shape == 7)
                        value(scene.archive.base.vertices, 5).x = 128;
                    if (shape == 8) {
                        value(scene.archive.base.models, 4).flags = 0x30;
                        value(scene.archive.base.subcurves, 4).control_x = 400;
                    }
                    constant_material(scene, kind);
                    native_pixels(scene,
                                  [](int x, int y) { return x < 40 && y < 30 ? Pixel::rgba8(0, 0, 0) : Pixel{}; });
                }
}
void outer_native_walks() {
    for (int depth : {32, 64}) {
        auto bow = box_scene(depth, 16, 16, 144, 144, 16);
        value(bow.archive.base.vertices, 1).y = 144;
        value(bow.archive.base.vertices, 2).x = 16;
        value(bow.archive.base.vertices, 3).x = 144;
        value(bow.archive.base.vertices, 3).y = 16;
        native_pixels(bow, [=](int x, int y) {
            unsigned samples{};
            for (int dy : {0, 1})
                for (int dx : {0, 1}) {
                    const int yy = 2 * y + dy, xx = 2 * x + dx;
                    samples += yy >= 2 && yy < 18 && xx >= std::min(yy, 20 - yy) && xx < std::max(yy, 20 - yy);
                }
            if (!samples)
                return Pixel{};
            return depth == 32 ? Pixel::rgba8(0, 0, 0, (255 * samples) / 4)
                               : Pixel{0, 0, 0, std::uint16_t((65535 * samples) / 4)};
        });
        auto flat = box_scene(depth, 16, 64, 144, 64, 16);
        native_pixels(flat, [](int, int) { return Pixel{}; });
        for (bool two_roots : {false, true}) {
            auto antenna = box_scene(depth, 0, 0, 640, 480, 64);
            const int loop = add_internal(antenna, std::array<VectorFaceVertex, 2>{{{0, 0}, {128, 128}}});
            auto& sub = value(antenna.archive.base.subcurves, 4);
            sub.vertex_a = 0;
            if (two_roots)
                sub.vertex_b = 2;
            value(antenna.archive.base.vertices, 0).subcurves.push_back(4);
            if (two_roots)
                value(antenna.archive.base.vertices, 2).subcurves.push_back(4);
            std::erase_if(antenna.archive.base.vertices,
                          [&](const auto& r) { return r.index == 4 || (two_roots && r.index == 5); });
            std::erase_if(antenna.archive.border.vertices, [&](int id) { return id == 4 || (two_roots && id == 5); });
            auto& m = value(antenna.archive.base.models, 4);
            m.target_kinds = {1, 1};
            m.targets = {1, 1};
            auto& outer = value(antenna.archive.regions, 1);
            outer.holes.clear();
            outer.outer.members.insert(outer.outer.members.begin(), {{4, 7}, {4, 0}});
            std::erase_if(antenna.archive.loops, [&](const auto& r) { return r.index == loop; });
            native_pixels(antenna, [](int x, int y) { return x < 40 && y < 30 ? Pixel::rgba8(0, 0, 0) : Pixel{}; });
        }
    }
}
void hole_native_walks() {
    for (int depth : {32, 64})
        for (int kind : {1, 2, 4})
            for (int shape = 0; shape < 3; ++shape) {
                auto scene = box_scene(depth, 0, 0, 640, 480, 64);
                add_real_hole(scene);
                const int first = scene.archive.base.high_water[0] + 1;
                add_real_hole(scene);
                const int lo = shape == 0 ? 14 : shape == 1 ? 16 : 44, hi = shape == 0 ? 18 : shape == 1 ? 24 : 52;
                for (auto& v : scene.archive.base.vertices)
                    if (v.index >= first) {
                        v.value.x = v.value.x == 192 ? lo * 16 : hi * 16;
                        v.value.y = v.value.y == 192 ? lo * 16 : hi * 16;
                    }
                constant_material(scene, kind);
                native_pixels(scene, [=](int x, int y) {
                    const bool outer = x < 40 && y < 30, a = x >= 12 && x < 20 && y >= 12 && y < 20,
                               b = x >= lo && x < hi && y >= lo && y < hi;
                    return outer != a != b ? Pixel::rgba8(0, 0, 0) : Pixel{};
                });
            }
    // A remote hole may share the archive, but cannot extend the outer Face's
    // visited physical block set. Within a visited block all walks still emit.
    auto far = box_scene(32, 0, 0, 640, 480, 512);
    add_real_hole(far);
    for (auto& v : far.archive.base.vertices)
        if (v.index >= 4) {
            v.value.x += 4800;
            v.value.y += 4800;
        }
    native_pixels(far, [](int x, int y) { return x < 40 && y < 30 ? Pixel::rgba8(0, 0, 0) : Pixel{}; });
    for (int depth : {32, 64}) {
        auto large = box_scene(depth, -1024, -1024, 9216, 9216, 512);
        const int loop = add_internal(
            large, std::array<VectorFaceVertex, 4>{{{1024, 1024}, {3072, 3072}, {3072, 1024}, {1024, 1024}}});
        value(large.archive.base.subcurves, 6).vertex_b = 4;
        value(large.archive.base.vertices, 4).subcurves.push_back(6);
        large.archive.base.vertices.pop_back();
        large.archive.border.vertices.pop_back();
        (void)loop;
        native_pixels(large, [](int x, int y) { return x < 256 && y < 256 ? Pixel{} : Pixel::rgba8(0, 0, 0); });
    }
}
void public_antenna() {
    for (int depth : {32, 64}) {
        auto source = containing_target(depth);
        source.document.layers[0].current_plane = 1;
        Document document(source.document);
        check(tree_line(document, {128, 128}, {384, 128}).performed, "public LINE creates the first internal trunk");
        const auto trunk = document.data;
        const auto r = tree_line(document, {0, 128}, {256, 128});
        check(r.performed && document.can_undo() && r.error.empty(),
              "public LINE joins the internal trunk to outer boundary through native Face admission");
        const auto result = document.data;
        const auto wire = encode_cel(result);
        const auto graph = decode_vector_paint_archive(result.layers[0]);
        check(value(graph.regions, 1).holes.empty() && graph.faces.size() == 1 && graph.base.lines.size() == 2,
              "outer antenna retains the Face and both actual Lines after joining its hole to outer");
        auto direct = trunk;
        const auto applied =
            apply_line_curve(direct, {VectorLineCurveKind::Line, {0, 128}, {}, {256, 128}}, {0, 0, 0, blue});
        check(applied.performed && encode_cel(direct) == wire,
              "direct LINE and public Session publish identical complete antenna CEL");
        const auto image = result.composite(depth);
        const auto expected = [](int x, int y) { return x < 40 && y < 30 ? Pixel::rgba8(0, 0, 255) : Pixel{}; };
        check(!result.has_unrendered_content() && every_pixel(image, expected),
              "actual antenna plus Line siblings retains independent complete blue rectangle RGBA");
        check(encode_cel(decode_cel(wire)) == retas_test::load_expectation::file(wire),
              "public antenna saves and reopens with every original selector and cache");
        document.undo();
        check(document.data.composite(depth).same_pixels(trunk.composite(depth)) &&
                  decode_vector_paint_archive(document.data.layers[0]).base.lines.size() == 1,
              "antenna Undo restores the trunk and its complete RGBA");
        document.redo();
        check(document.data.composite(depth).same_pixels(image) &&
                  decode_vector_paint_archive(document.data.layers[0]).base.lines.size() == 2,
              "antenna Redo restores both Lines and the native Face output");
    }
}
}  // namespace
int main() {
    try {
        internal_native_walks();
        outer_native_walks();
        hole_native_walks();
        public_antenna();
        std::cout << checks << " native Face topology checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
