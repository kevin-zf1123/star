#include "retas/spuit.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/vector_extension_archive.hpp"
#include "vector_document_geometry_fixture.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>
namespace {
int checks{};
void check(bool v, const char* message) {
    ++checks;
    if (!v)
        throw std::runtime_error(message);
}
void vector_lines() {
    using namespace retas;
    auto data = decode_cel(retas_test::vector_line_fixture(32, 0x22100000, 0x21120001));
    const auto before = encode_cel(data);
    const auto sample = [&](Point point, bool aa = true) {
        return sample_spuit_planes(data, SpuitSource::SelectedPlane, point, true, aa);
    };
    check(sample({12, 8}).color == Pixel{0, 0, 65535, 65535},
          "vector Line Spuit uses raw geometry and stored LC color");
    check(sample({12, 9}).color == Pixel{0, 0, 65535, 65535},
          "vector Line width boundary is inclusive at exact half width");
    check(sample({12, 9.1}).color == Pixel{0, 0, 0, 0},
          "vector Line width miss falls through to the common alpha fallback");
    check(sample({8, 8}).color == Pixel{0, 0, 0, 0},
          "linear Line start hit retains saved-control strict endpoint gate");
    check(encode_cel(data) == before, "raw vector Line sampling preserves all persisted fields");
    auto graph = decode_vector_line_archive(data.layers[0]);
    graph.lines.push_back(graph.lines[0]);
    graph.lines.back().index = 1;
    graph.lines.back().value.color = 0x0000ffffffffffffull;
    graph.high_water[5] = 1;
    Writer ids;
    ids.i32(2);
    ids.i32(0);
    ids.i32(1);
    data.layers[0].planes[0].specific = ids.data;
    // Each Line owns its own MC/SC chain; duplicate material shapes cannot
    // share the intrusive MC Line membership.
    auto model = graph.models[0];
    model.index = 1;
    model.value.line = 1;
    model.value.subcurves = {1};
    graph.models.push_back(model);
    auto sub = graph.subcurves[0];
    sub.index = 1;
    sub.value.model = 1;
    graph.subcurves.push_back(sub);
    graph.lines[1].value.members[0].model = 1;
    graph.vertices[0].value.subcurves.push_back(1);
    graph.vertices[1].value.subcurves.push_back(1);
    graph.high_water[2] = graph.high_water[3] = 1;
    data.layers[0].specific = encode_vector_line_archive(graph);
    check(sample({12, 8}, true).color == Pixel{0, 0, 65535, 65535} &&
              sample({12, 8}, false).color == Pixel{65535, 65535, 65535, 0},
          "VecAntiAlias selects saved forward/reverse Line order and raw white-alpha-zero owns its hit");
    auto variable = decode_cel(retas_test::vector_line_fixture());
    auto width = decode_vector_line_archive(variable.layers[0]);
    width.vertices[0].value.x = 0;
    width.vertices[0].value.y = 0;
    width.vertices[1].value.x = 3;
    width.vertices[1].value.y = 0;
    width.subcurves[0].value.control_x = 1;
    width.subcurves[0].value.control_y = 0;
    width.subcurves[0].value.scales = {0, 1};
    width.models[0].value.flags = 1;
    width.models[0].value.scalars = {0, 0, 4, 1, -2, -2, 6, 3};
    width.lines[0].value.half_width_bits = 0x3f400000;
    width.lines[0].value.archived_bounds = {-2, -2, 6, 3};
    width.scales = {{0, {0x3f800000, 0}, {}}, {1, {0x40000000, 0x3f800000}, {}}};
    width.high_water[1] = 1;
    variable.layers[0].specific = encode_vector_line_archive(width);
    check(sample_spuit_planes(variable, SpuitSource::SelectedPlane, {1.0 / 16, 1.0 / 16}, true).color ==
              Pixel{0, 0, 65535, 65535},
          "variable-width interpolation retains binary64 precision after nearest F32 parameter");
    auto shape = decode_cel(retas_test::vector_extension_fixture(true));
    auto archive = decode_vector_shape_archive(shape.layers[0]);
    for (auto& object : archive.shapes) {
        object.value.line = -1;
        object.value.region = 0;
    }
    shape.layers[0].specific = encode_vector_shape_archive(archive);
    const auto result = sample_spuit_planes(shape, SpuitSource::SelectedPlane, {12, 12}, true);
    check(result.color == Pixel{65535, 0, 0, 65535}, "Shape Spuit with no Line queries the Region first Face material");
    shape.layers[0].planes.push_back(shape.layers[0].planes[0]);
    shape.layers[0].planes.back().common.flags[1] = 0;
    check(!sample_spuit_planes(shape, SpuitSource::SelectedPlane, {12, 12}, true).error.empty(),
          "Shape Spuit rejects competing ownership from a hidden sibling before returning a hit");
    shape.layers[0].planes.pop_back();
    auto& target = shape.layers[0].planes[0];
    Reader source(target.specific);
    auto topology = source.section(), lines = source.section(), paint = source.section();
    Writer repeated;
    repeated.section(topology.rest());
    repeated.section(lines.rest());
    repeated.section(paint.rest());
    repeated.i32(3);
    repeated.i32(64);
    repeated.i32(91);
    repeated.i32(64);
    target.specific = repeated.data;
    check(!sample_spuit_planes(shape, SpuitSource::SelectedPlane, {12, 12}, true).error.empty(),
          "Shape Spuit rejects a repeated intrusive extension pointer within one owner list");
}
void run() {
    {
        auto d = retas::make_document(8, 8, 64);
        auto& l = d.layers[0];
        auto& p = l.planes[0];
        l.family = 0x21200000;
        p.family = 0x22100001;
        p.raster.reset();
        p.common.width = p.common.height = p.common.depth = 0;
        p.common.resolution = l.common.resolution * 16;
        retas::VectorPaintArchive a;
        a.regions = {{0, {{{}, 0, {}, {}}, {}, {0}}, {}}};
        a.border.regions = {0};
        a.faces = {{0, {0, 1, 0x0000ffffffffffffull, -1}, {}}};
        const auto lists = [&](int grads, int textures = 0) {
            retas::Writer w;
            w.i32(1);
            w.i32(0);
            w.i32(grads);
            if (grads)
                w.i32(0);
            w.i32(textures);
            if (textures)
                w.i32(0);
            p.specific = w.data;
        };
        lists(0);
        l.specific = retas::encode_vector_paint_archive(a);
        const auto sample = [&](retas::Point point) {
            return retas::sample_spuit_planes(d, retas::SpuitSource::SelectedPlane, point, true);
        };
        check(sample({1, 1}).color == retas::Pixel{65535, 65535, 65535, 0},
              "vector Paint material owns its hit even for white RGB and zero alpha");
        check(sample({-2, -2}).color == retas::Pixel{65535, 65535, 65535, 0},
              "native empty-outer Paint Region samples exterior without a render certificate");
        a.faces[0].value.flags = 4;
        a.faces[0].value.material = -1;
        l.specific = retas::encode_vector_paint_archive(a);
        check(!sample({1, 1}).error.empty(), "missing active texture is rejected before native material dereference");
        retas::VectorArchiveTexture texture;
        texture.offscreen = {0, 0, 0, 0};
        texture.faces = {0};
        texture.scale_x_bits = texture.scale_y_bits = 0x3f800000;
        a.textures = {{0, retas::encode_vector_texture(texture), {}}};
        a.faces[0].value.material = 0;
        a.face_high_water[5] = 0;
        lists(0, 1);
        l.specific = retas::encode_vector_paint_archive(a);
        check(sample({1, 1}).color == retas::Pixel{0x7fff, 0x7fff, 0x7fff, 0xffff},
              "real native texture with null image samples opaque WORD half gray");
        a.textures.clear();
        a.face_high_water[5] = -1;
        a.faces[0].value.flags = 2;
        a.faces[0].value.material = 0;
        retas::VectorArchiveGradation grad;
        grad.flags = 1;
        grad.end_x = 32;
        grad.stops = {0, 1};
        grad.faces = {0};
        a.gradations = {{0, retas::encode_vector_gradation(grad), {}}};
        a.gradnodes = {{0, retas::encode_vector_gradnode({0xffff00000000ffffull, 0, {}}), {}},
                       {1, retas::encode_vector_gradnode({0xffffffff00000000ull, 0x3f800000, {}}), {}}};
        a.face_high_water[3] = 1;
        lists(1);
        l.specific = retas::encode_vector_paint_archive(a);
        const auto before = l.specific;
        check(sample({1, 0}).color == retas::Pixel{32767, 0, 32767, 65535},
              "vector Paint samples the native gradient at plane raw16 coordinates");
        l.common.x = 3;
        l.common.y = -2;
        p.common.x = 400;
        p.common.y = 500;
        check(sample({4, -2}).color == retas::Pixel{32767, 0, 32767, 65535} && l.specific == before,
              "vector Spuit subtracts owner origin, ignores child position and preserves the archive");
    }
    for (int depth : {1, 2, 8, 16, 24}) {
        auto packed = retas::make_document(8, 8, 32);
        auto& p = packed.layers[0].planes[0];
        p.common.depth = depth;
        p.raster = retas::Raster(8, 8, depth);
        p.raster->color_order = depth == 24 ? 4 : 0;
        auto bytes = std::make_shared<retas::Bytes>(p.raster->tile_bytes(), 0);
        p.raster->tiles[{0, 0}] = bytes;
        const auto published = p.pixels_changed;
        if (depth == 1)
            (*bytes)[0] = 0x80;
        if (depth == 2)
            (*bytes)[0] = 0xe0;  // black code3, white code2, empty code0
        if (depth == 8)
            (*bytes)[0] = 73;
        if (depth == 16) {
            (*bytes)[0] = 73;
            (*bytes)[1] = 91;
        }
        if (depth == 24) {
            (*bytes)[0] = 19;
            (*bytes)[1] = 31;
            (*bytes)[2] = 47;
        }
        const auto expected = depth == 16   ? retas::Pixel::rgba8(91, 91, 91, 73)
                              : depth == 24 ? retas::Pixel::rgba8(47, 31, 19)
                                            : retas::Pixel::rgba8(0, 0, 0, depth == 8 ? 73 : 255);
        const auto sample = retas::sample_spuit_planes(packed, retas::SpuitSource::SelectedPlane, {0, 0}, true);
        check(sample.error.empty() && sample.color == expected,
              "packed Spuit reads native coverage, gray and BGR channels");
        check(bytes == p.raster->tiles.at({0, 0}) && p.pixels_changed == published,
              "Spuit preserves raw backing and pixel publication state");
        if (depth == 2)
            check(retas::sample_spuit_planes(packed, retas::SpuitSource::SelectedPlane, {1, 0}, true).color ==
                      retas::Pixel{0, 0, 0, 0},
                  "packed2 white code falls through to transmit fallback");
        p.family = 0x11110001;
        auto line = expected;
        line.a = 65535;
        check(retas::sample_spuit_planes(packed, retas::SpuitSource::SelectedPlane, {0, 0}, true).color == line,
              "packed Main Line forces opaque accepted sample");
    }
    const auto red = retas::Pixel{54001, 12002, 3003, 41004}, blue = retas::Pixel{5005, 16006, 49007, 26008};
    for (int depth : {32, 64}) {
        auto d = retas::make_document(32, 32, depth);
        auto& first = d.layers.front();
        first.planes[0].raster->set_pixel(4, 5, red);
        auto upper = first;
        upper.planes[0].raster = retas::Raster(32, 32, depth);
        upper.planes[0].raster->set_pixel(4, 5, blue);
        upper.common.opacity = 0;
        d.layers.push_back(std::move(upper));
        const auto stored_red = d.layers[0].planes[0].raster->pixel(4, 5),
                   stored_blue = d.layers[1].planes[0].raster->pixel(4, 5);
        auto sample = [&](retas::SpuitSource source, retas::Point p, bool alpha = true) {
            return retas::sample_spuit_planes(d, source, p, alpha);
        };
        check(sample(retas::SpuitSource::SelectedPlane, {4, 5}).color == stored_red,
              "selected source ignores upper layers and preserves raw channel precision");
        check(sample(retas::SpuitSource::TopmostPlane, {4, 5}).color == stored_blue,
              "topmost source reads visible upper plane even at zero layer opacity");
        d.layers[1].planes[0].common.flags[1] = 0;
        check(sample(retas::SpuitSource::TopmostPlane, {4, 5}).color == stored_red, "topmost skips hidden plane");
        d.current_layer = 1;
        check(sample(retas::SpuitSource::SelectedPlane, {4, 5}).color == stored_blue,
              "raw selected-plane dispatcher can read a hidden plane; active tool applies a separate visibility gate");
        d.current_layer = 0;
        d.layers[1].planes[0].common.flags[1] = 1;
        d.layers[1].planes[0].raster->set_pixel(4, 5, retas::Pixel::rgba8(255, 255, 255));
        check(sample(retas::SpuitSource::TopmostPlane, {4, 5}).color == stored_red,
              "opaque pure white is skipped by raster topmost sampling");
        d.layers[1].planes[0].raster->set_pixel(4, 5, retas::Pixel{blue.r, blue.g, blue.b, 0});
        check(sample(retas::SpuitSource::TopmostPlane, {4, 5}).color == stored_red,
              "transparent hidden RGB does not shadow a lower sample");
        d.layers[0].planes[0].family = 0x11110001;
        auto expected = stored_red;
        expected.a = 65535;
        check(sample(retas::SpuitSource::SelectedPlane, {4, 5}).color == expected,
              "Main Line family forces accepted nonwhite alpha opaque");
        check(sample(retas::SpuitSource::SelectedPlane, {31, 31}).color == retas::Pixel{0, 0, 0, 0},
              "no nonwhite sample with UseAlpha enabled returns native packed-zero transmit color");
        check(sample(retas::SpuitSource::SelectedPlane, {31, 31}, false).color == retas::Pixel::rgba8(255, 255, 255),
              "UseAlpha disabled returns opaque white fallback");
        d.layers[0].planes[0].common.opacity_mode = 5;
        check(sample(retas::SpuitSource::TopmostPlane, {31, 31}).color == retas::Pixel::rgba8(255, 255, 255),
              "current white-key plane forces opaque white even for topmost fallback");
    }
    auto d = retas::make_document(32, 32, 64);
    auto& layer = d.layers[0];
    auto& plane = layer.planes[0];
    plane.raster->set_pixel(0, 0, red);
    plane.raster->set_pixel(4, 6, blue);
    auto selected = [&](retas::Point p) {
        return retas::sample_spuit_planes(d, retas::SpuitSource::SelectedPlane, p, true);
    };
    check(selected({-0.8, -0.2}).color == red,
          "negative fractional mapped coordinates truncate toward zero before bounds lookup");
    layer.common.x = 10;
    layer.common.y = -3;
    check(selected({14, 3}).color == blue, "layer position is removed before sampling");
    plane.common.x = 7;
    plane.common.y = 9;
    check(selected({14, 3}).color == blue, "native Spuit intentionally does not subtract the stored plane position");
    plane.common.resolution = plane.raster->resolution = 288;
    check(selected({12, 0}).color == blue, "plane-to-owner DPI ratio maps coordinates before truncation");
    check(!selected({std::numeric_limits<double>::quiet_NaN(), 0}).error.empty(),
          "nonfinite sample input is rejected without unsafe integer conversion");
    plane.common.resolution = 0;
    check(!selected({12, 0}).error.empty(), "invalid target resolution is rejected");
    plane.common.resolution = plane.raster->resolution = 144;
    plane.family = 0x22100001;
    plane.raster.reset();
    check(!selected({12, 0}).error.empty(),
          "unimplemented vector material is explicit rather than sampled as a lower layer");
    plane.family = 0x40000001;
    check(!selected({12, 0}).error.empty(), "selected-plane availability rejects unsupported auxiliary family");
}
}  // namespace
int main() {
    try {
        vector_lines();
        run();
        std::cout << checks << " Spuit core checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
