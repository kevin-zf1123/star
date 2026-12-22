#include "retas/vector_face_render.hpp"
#include "../src/vector/vector_clipboard_context.hpp"
#include <iostream>
#include <limits>

namespace {
using namespace retas;
using namespace retas::vector_render_detail;
int checks{};
void check(bool ok, const char* message) {
    ++checks;
    if (!ok)
        throw std::runtime_error(message);
}
VectorFaceGeometry square() {
    VectorFaceGeometry g;
    g.color = 0xffff000000000000ull;
    g.vertices = {{64, 64}, {192, 64}, {192, 192}, {64, 192}};
    VectorFaceModel m;
    m.flags = 3;
    m.inside_loop = 0;
    for (unsigned i = 0; i < 4; ++i)
        m.spans.push_back({i, (i + 1) % 4, g.vertices[i].x, g.vertices[i].y});
    g.models.push_back(m);
    g.loops.push_back({{{0, 1}}});
    return g;
}
void bounds() {
    const VectorBounds box{2, 3, 7, 11};
    check(clipboard_transform_bounds(box, {0, -2, 30, 3, 0, -4}) == VectorBounds{8, 2, 24, 17},
          "rotated bounds visit all four corners before signed truncation");
    check(clipboard_transform_bounds(box, {-2, 0, 30, 0, 3, -4}) == VectorBounds{16, 5, 26, 29},
          "reflection orders extrema rather than returning an inverted box");
    check(clipboard_transform_bounds(box, {1, -2, .25, 1, 1, -.5}) == VectorBounds{-19, 4, 1, 17},
          "opposing shear extrema come from different off-diagonal corners");
    VectorRenderContext c{32, 32, 32, 144, 16, {}, std::nullopt, 2};
    c.clipboard_affine = true;
    c.clipboard_matrix = {0, -.0625, 20, .0625, 0, 2};
    c.clipboard_inverse = {0, 16, -32, -16, 0, 320};
    check(clipboard_raw_block({0, 0, 32, 32}, c) == VectorBounds{-32, -192, 488, 328},
          "inverse four-corner block retains AA2 common halo on right and bottom");
    c.clipboard_matrix = {.3, 0, 0, 0, .3, 0};
    c.clipboard_inverse = {1 / .3, 0, 0, 0, 1 / .3, 0};
    check(clipboard_raw_block({0, 0, 1, 1}, c) == VectorBounds{0, 0, 12, 12},
          "truncated roundtrip shrink adds one shared unit to the AA2 halo");
    c.depth = 1;
    check(clipboard_raw_block({0, 0, 1, 1}, c) == VectorBounds{0, 0, 4, 4},
          "bit destination omits AA base halo but retains the roundtrip correction");
    for (double invalid : {std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
        bool denied = false;
        try {
            (void)clipboard_transform_bounds(box, {invalid, 0, 0, 0, 1, 0});
        } catch (const std::invalid_argument&) {
            denied = true;
        }
        check(denied, "nonfinite transformed corner rejects before integer conversion");
    }
    c.clipboard_inverse = {1, 0, -2147483648., 0, 1, 0};
    bool bounded = false;
    try {
        (void)clipboard_raw_block({0, 0, 1, 1}, c);
    } catch (const std::invalid_argument&) {
        bounded = true;
    }
    check(bounded, "signed32-valid inverse bounds cannot overflow router neighbor probes");
    c.clipboard_matrix = {1, 0, 1073741824., 0, 1, 0};
    bounded = false;
    try {
        (void)clipboard_quantize({0, 0}, c, 1);
    } catch (const std::invalid_argument&) {
        bounded = true;
    }
    check(bounded, "signed32-valid transformed points cannot overflow router point differences");
}
void pixels() {
    const auto g = square();
    const std::array<const VectorFaceGeometry*, 1> faces{&g};
    const std::array<VectorFacePlaneView, 1> planes{{{faces}}};
    for (int depth : {32, 64})
        for (int transform = 0; transform < 3; ++transform)
            for (int shift : {0, 244}) {
                VectorRenderContext c{32 + shift, 32 + shift, depth, 144, 16, {}, std::nullopt, 2};
                c.clipboard_affine = true;
                if (transform == 0) {
                    c.clipboard_matrix = {0, -.0625, 20, .0625, 0, 2};
                    c.clipboard_inverse = {0, 16, -32, -16, 0, 320};
                }
                if (transform == 1) {
                    c.clipboard_matrix = {-.0625, 0, 20, 0, .0625, 2};
                    c.clipboard_inverse = {-16, 0, 320, 0, 16, -32};
                }
                if (transform == 2) {
                    c.clipboard_matrix = {.0625, .0625, 0, 0, .0625, 0};
                    c.clipboard_inverse = {16, -16, 0, 0, 16, 0};
                }
                c.clipboard_matrix[2] += shift;
                c.clipboard_matrix[5] += shift;
                c.clipboard_inverse[2] -= shift * (c.clipboard_inverse[0] + c.clipboard_inverse[1]);
                c.clipboard_inverse[5] -= shift * (c.clipboard_inverse[3] + c.clipboard_inverse[4]);
                const auto image = render_vector_face_planes(planes, c);
                for (int y = 0; y < c.height; ++y)
                    for (int x = 0; x < c.width; ++x) {
                        unsigned hits{};
                        for (int j : {0, 1})
                            for (int i : {0, 1}) {
                                const int xx = 2 * (x - shift) + i, yy = 2 * (y - shift) + j;
                                hits += transform == 2 ? (yy >= 8 && yy < 24 && xx >= 8 + yy && xx < 24 + yy)
                                                       : (xx >= 16 && xx < 32 && yy >= 12 && yy < 28);
                            }
                        const Pixel wanted = !hits         ? Pixel{}
                                             : depth == 32 ? Pixel::rgba8(0, 0, 0, (255 * hits) / 4)
                                                           : Pixel{0, 0, 0, std::uint16_t((65535 * hits) / 4)};
                        check(image.pixel(x, y) == wanted,
                              "rotated reflected or sheared Face whole RGBA equals independent sample-grid literal");
                    }
                auto clipped = c;
                clipped.clip = VectorBounds{10 + shift, 8 + shift, 11 + shift, 9 + shift};
                const auto partial = render_vector_face_planes(planes, clipped);
                check(partial.pixel(10 + shift, 8 + shift) == image.pixel(10 + shift, 8 + shift),
                      "affine one-pixel publication retains full physical block routing");
                std::stop_source stop;
                stop.request_stop();
                bool cancelled = false;
                try {
                    (void)render_vector_face_planes(planes, c, stop.get_token());
                } catch (const std::runtime_error&) {
                    cancelled = true;
                }
                check(cancelled, "affine render cancellation publishes no raster");
            }
}
}  // namespace
int main() {
    try {
        bounds();
        pixels();
        std::cout << checks << " affine vector context checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
