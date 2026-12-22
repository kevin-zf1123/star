#include "../src/vector/geometry/vector_material_geometry.hpp"
#include <iostream>
namespace {
using namespace retas;
using namespace retas::vector_material_detail;
int checks{};
void check(bool v, const char* text) {
    ++checks;
    if (!v)
        throw std::runtime_error(text);
}
template <class F> void rejects(F f, const char* text) {
    bool rejected{};
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, text);
}
VectorArchiveGradation gradient(unsigned flags, int x, int y, int bx, int by, unsigned ratio = 0x3f000000) {
    VectorArchiveGradation g;
    g.flags = flags;
    g.start_x = x;
    g.start_y = y;
    g.end_x = bx;
    g.end_y = by;
    g.minor_ratio_bits = ratio;
    g.stops = {4, 9};
    g.faces = {-17, 2, 2};
    g.suffix = {0xba};
    return g;
}
VectorArchiveTexture texture(int x = -3, int y = 5) {
    VectorArchiveTexture t;
    t.origin_x = x;
    t.origin_y = y;
    t.scale_x_bits = 0x40800000;
    t.scale_y_bits = 0x40400000;
    t.shear_x_bits = 0x3f800000;
    t.flags = 0xaabb0001;
    t.faces = {-17, 2, 2};
    t.offscreen = {0, 0, 0, 2, 0xde, 0xad};
    t.metadata = {0x81, 0x40, 0, 0x0d};
    t.suffix = {0xfa};
    return t;
}
}  // namespace
int main() {
    try {
        auto g = gradient(0xdead0001, -3, 5, 1, 5, 0x7fc12345);
        const auto before = g;
        transform(g, {1.5, 1.5, 0, 0});
        check(g.start_x == -4 && g.start_y == 7 && g.end_x == 1 && g.end_y == 7 && g.minor_ratio_bits == 0x7fc12345,
              "linear material adds untruncated transformed origin before one endpoint truncation");
        check(g.flags == before.flags && g.stops == before.stops && g.faces == before.faces &&
                  g.suffix == before.suffix,
              "linear transform preserves full flags, pointer lists and suffix");
        g = gradient(3, 0, 0, 4, 3);
        transform(g, {2, 1, 0, 0});
        check(g.end_x == 3 && g.end_y == 5,
              "linear nonuniform scaling projects axis onto transformed isoline normal, rather than scaling endpoint");
        for (unsigned flags : {1u, 2u, 0xffffffffu}) {
            g = gradient(flags, -7, 13, -7, 13, 0x7fc01234);
            const auto same = g;
            transform(g, {2, 3, 99, -77});
            check(g == same,
                  "collapsed gradient axis returns without transforming origin or interpreting inactive minor scalar");
        }
        g = gradient(2, 0, 0, 3, 4);
        transform(g, {2, 2, 0, 0});
        check(g.end_x == 6 && g.end_y == 7 && g.minor_ratio_bits == 0x3f000000,
              "radial axis angle is stored as F32 before trig and produces static6,7 endpoint literal");
        g = gradient(2, 0, 0, 10, 0);
        transform(g, {1.5, 2, 0, 0});
        check(g.end_x == 15 && g.end_y == 0 && g.minor_ratio_bits == 0x3f2aaaab,
              "radial36-angle sample reconstruction preserves first equal maximum and derives F32 ratio");
        g = gradient(2, -3, 5, 7, 5);
        transform(g, {2, 1, 7, -3});
        check(g.start_x == 1 && g.start_y == 2 && g.end_x == 21 && g.end_y == 2 && g.minor_ratio_bits == 0x3e800000,
              "radial samples include translation only in final coordinates");
        g = gradient(2, 0, 0, 3, 4, 0x7fc00001);
        rejects([&] { transform(g, {2, 2, 0, 0}); }, "radial active NaN minor axis rejects");
        g = gradient(2, std::numeric_limits<int>::min(), 0, std::numeric_limits<int>::max(), 0);
        rejects([&] { transform(g, {1, 1, 0, 0}); }, "native DWORD radial axis subtraction overflow rejects");
        g = gradient(2, std::numeric_limits<int>::min(), 0, 0, 0, 0);
        transform(g, {0.0001, 0.0001, 0, 0});
        check(g.start_x == -214748 && g.end_x == 0,
              "INT_MIN radius subtraction remains valid while axis angle subtracts converted PointD coordinates");
        auto t = texture();
        const auto raw = t;
        transform(t, {1.5, 1.5, 0, 0});
        check(t.origin_x == -4 && t.origin_y == 7 && t.scale_x_bits == 0x40c00000 && t.scale_y_bits == 0x40900000 &&
                  t.rotation_bits == 0 && t.shear_x_bits == 0x3faaaaab,
              "texture basis decomposition reconstructs scales, angle and shear from full transformed bases");
        check(t.offscreen == raw.offscreen && t.metadata == raw.metadata && t.flags == raw.flags &&
                  t.faces == raw.faces && t.suffix == raw.suffix,
              "texture transform never decodes or canonicalizes embedded image or metadata bytes");
        for (bool zero_x : {false, true}) {
            t = texture();
            if (zero_x)
                t.scale_x_bits = 0;
            else {
                t.scale_y_bits = 0;
                t.shear_x_bits = 0;
            }
            const auto old = t;
            transform(t, {1.5, 2, 7, -3});
            check(t.origin_x == 2 && t.origin_y == 7 && t.scale_x_bits == old.scale_x_bits &&
                      t.scale_y_bits == old.scale_y_bits && t.rotation_bits == old.rotation_bits &&
                      t.shear_x_bits == old.shear_x_bits,
                  "zero basis updates origin and retains all four original scalar fields");
        }
        t = texture();
        t.scale_y_bits = 0;
        transform(t, {1.5, 1.5, 0, 0});
        check(t.scale_x_bits == 0x40c00000 && t.scale_y_bits == 0 && t.shear_x_bits == 0x3f800000,
              "nonzero parallel texture bases rebuild lengths but preserve old shear when sine is zero");
        t = texture(0, 0);
        t.scale_x_bits = t.scale_y_bits = 0x3f800000;
        t.shear_x_bits = 0;
        t.rotation_bits = 0x42340000;
        transform(t, {1, 1, 0, 0});
        check(t.rotation_bits == 0x4233ffff, "native rounded degree multiplier yields F32 angle44.999996 instead of45");
        t = texture();
        t.rotation_bits = 0x7f7fffff;
        rejects([&] { transform(t, {1, 1, 0, 0}); },
                "texture C2 out-of-domain trig branch rejects before publishing scalar reconstruction");
        t = texture();
        t.scale_x_bits = 0x7fc01111;
        rejects([&] { transform(t, {1, 1, 0, 0}); }, "active nonfinite texture basis rejects");
        t = texture();
        t.scale_x_bits = 0x7f7fffff;
        rejects([&] { transform(t, {2, 2, 0, 0}); }, "transformed texture scale checks F32 narrowing overflow");
        g = gradient(1, 0, 0, 1, 0);
        transform(g, {0, 1, 0, 0});
        check(g.start_x == 0 && g.end_x == 0,
              "singular copy matrix follows native gradient projection without requiring an inverse");
        std::cout << checks << " vector material geometry behavior checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
