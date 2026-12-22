#include "vector_document_geometry_fixture.hpp"
#include "retas/light_table.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/layer_plane.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_tile{};
constexpr std::uint64_t red = 0x800000000000ffffull, blue = 0x8000ffff00000000ull, white = 0x8000ffffffffffffull;
void check(bool v, const char* why) {
    ++checks;
    if (!v)
        throw std::runtime_error(why);
}
template <class F> void rejects(F f, const char* why) {
    bool bad{};
    try {
        f();
    } catch (const std::exception&) {
        bad = true;
    }
    check(bad, why);
}
Raster source(const DocumentData& d, LightTableVectorQuality q = LightTableVectorQuality::Normal1) {
    return prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform, q, {});
}
struct Sample {
    DocumentData data;
    int x, y;
    Pixel raw;
    bool ruler{}, material{};
};
Sample sample(int kind, bool pale = false) {
    if (kind == 0) {
        auto d = decode_cel(vector_ruler_render_fixture());
        auto a = decode_vector_ruler_archive(d.layers[0]);
        a.base.lines[0].value.color = blue;
        d.layers[0].specific = encode_vector_ruler_archive(a);
        d.layers[0].planes[0].common.color = pale ? white : red;
        return {d, 32, 16, Pixel::rgba8(255, 0, 0, 128), true};
    }
    if (kind == 1) {
        auto d = decode_cel(vector_shape_render_fixture());
        auto a = decode_vector_shape_archive(d.layers[0]);
        a.paint.base.lines[0].value.color = pale ? white : red;
        a.paint.faces[0].value.color = pale ? 0 : blue;
        d.layers[0].specific = encode_vector_shape_archive(a);
        return {d, 16, 16, pale ? Pixel::rgba8(255, 255, 255, 128) : Pixel::rgba8(170, 0, 83, 191)};
    }
    if (kind < 5) {
        auto d = decode_cel(vector_stored_line_fixture(32, 2, false, false, true,
                                                       kind == 2   ? 0x22100000
                                                       : kind == 3 ? 0x24400000
                                                                   : 0x20000200));
        auto a = decode_vector_line_archive(d.layers[0]);
        a.lines[0].value.color = pale ? white : blue;
        d.layers[0].specific = encode_vector_line_archive(a);
        return {d, 16, 8, Pixel::rgba8(0, 0, 255, 128)};
    }
    auto d = decode_cel(vector_paint_fixture(32, kind == 5 ? 0x21200000 : 0x20800000));
    auto a = decode_vector_paint_archive(d.layers[0]);
    a.faces[0].value.color = pale ? white : blue;
    d.layers[0].specific = encode_vector_paint_archive(a);
    return {d, 16, 16, Pixel::rgba8(0, 0, 255, 128), false, kind == 5};
}
Layer text(bool ink = true) {
    Layer l;
    l.family = 0x40000800;
    l.common.width = 64;
    l.common.height = 32;
    l.common.resolution = 72;
    l.common.opacity = 50;
    Plane p;
    p.family = 0x40000004;
    p.common.resolution = 144;
    TextParameters t;
    t.text = ink ? ascii("Hg") : Bytes{};
    t.font_name = ascii("Arial");
    t.font_size = 8;
    t.text_anchor = {3, 3};
    t.text_color = 0x00332211;
    p.specific = encode_text_parameters(t);
    l.planes.push_back(p);
    return l;
}
Layer inverse(const BaseInfo& base) {
    LayerCreateOptions o;
    o.family = 0x40000200;
    auto l = make_layer(base, o);
    AdjustParameters p;
    p.kind = FilterKind::Level;
    LevelSettings s;
    s.channels[0].output_low = 255;
    s.channels[0].output_high = 0;
    p.settings = s;
    l.planes[0].specific = encode_adjust_parameters(p);
    return l;
}
void lazy() {
    // D8 values are independent literals for rtMulDiv(255,percent,100).
    constexpr std::array<std::array<int, 2>, 4> densities{{{0, 0}, {1, 3}, {50, 127}, {100, 255}}};
    for (int kind = 0; kind < 7; ++kind)
        for (auto quality : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2})
            for (int mode : {1, 2, 3, 4, 5})
                for (auto density : densities) {
                    auto s = sample(kind);
                    auto& l = s.data.layers[0];
                    l.common.opacity = density[0];
                    l.common.opacity_mode = mode;
                    l.runtime_vector_cache_extent = {4, 5, 6, 7};
                    const auto wire = encode_cel(s.data);
                    const auto result = source(s.data, quality);
                    const unsigned a = mode == 2    ? 255
                                       : s.material ? unsigned(s.raw.a / 257)
                                                    : unsigned(s.raw.a / 257) * (density[1] + 1) >> 8;
                    auto expected = s.raw;
                    expected.a = std::uint16_t(a * 257);
                    if (s.ruler && !a)
                        expected = {};
                    const auto actual = result.pixel(s.x, s.y);
                    if (actual != expected)
                        std::cerr << "kind=" << kind << " quality=" << int(quality) << " mode=" << mode
                                  << " density=" << density[0] << " actual=" << actual.r / 257 << "," << actual.g / 257
                                  << "," << actual.b / 257 << "," << actual.a / 257 << " expected=" << expected.r / 257
                                  << "," << expected.g / 257 << "," << expected.b / 257 << "," << expected.a / 257
                                  << "\n";
                    check(
                        actual == expected,
                        "vector owner applies one outer density conversion; mode2 ignores percent while modes1/3/4/5 share normal transfer");
                    check(encode_cel(s.data) == wire && l.runtime_vector_cache_extent == Rect{4, 5, 6, 7},
                          "owner scalar source leaves native bytes and external runtime extent unchanged");
                }
    for (int kind = 0; kind < 7; ++kind) {
        auto s = sample(kind, true);
        s.data.layers[0].common.opacity_mode = 5;
        check(source(s.data).pixel(s.x, s.y) == Pixel::rgba8(255, 255, 255, 128),
              "owner5 does not white-key a white128 sample from its fresh child-mode1 carrier");
    }
}
void copy_and_scope() {
    auto s = sample(0);
    s.data.layers[0].common.opacity = 0;
    s.data.layers.push_back(text(false));
    check(source(s.data).pixel(32, 16) == Pixel::rgba8(255, 0, 0, 0),
          "density0 Ruler still renders/cache-copies latent RGB when empty Text enables root copy");
    s.data.layers.pop_back();
    check(source(s.data).pixel(32, 16) == Pixel{},
          "density0 noncopy contributes no pixels after complete geometry rendering");
    auto d = make_document(64, 32);
    d.layers = {text()};
    const auto baseline = source(d);
    auto small = sample(0).data.layers[0];
    small.common.width = 1;
    small.common.height = 1;
    small.common.opacity = 0;
    small.common.opacity_mode = 2;
    d.layers.insert(d.layers.begin(), small);
    const auto opaque = source(d);
    bool seen{};
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x)
            if (baseline.pixel(x, y).a) {
                seen = true;
                check(
                    opaque.pixel(x, y) == baseline.pixel(x, y) &&
                        opaque.pixel(x, y) == Pixel::rgba8(137, 145, 154, 127),
                    "small Ruler mode2 ignores typed copy locally without changing global Text copy/finish outside its cache");
            }
    check(seen && opaque.pixel(0, 0) == Pixel::rgba8(255, 255, 255),
          "small opaque Ruler fills its own blank cache extent while preserving outer Text root decision");
    for (int kind = 0; kind < 7; ++kind) {
        s = sample(kind);
        auto lower = make_document(s.data.base.width(), s.data.base.height()).layers[0];
        lower.planes[0].raster->set_pixel(s.x, s.y, Pixel::rgba8(255, 0, 0));
        s.data.layers.insert(s.data.layers.begin(), lower);
        s.data.layers[1].common.opacity_mode = 4;
        const auto q = source(s.data).pixel(s.x, s.y);
        if (kind != 0 && kind != 1)
            check(q == Pixel::rgba8(127, 0, 128),
                  "reference mode4 continues below the owner and uses normal source alpha");
        else
            check(q.a == 65535, "reference mode4 continues lower General ink for Ruler/Shape too");
        s = sample(kind);
        s.data.layers[0].common.opacity = 0;
        s.data.layers[0].common.opacity_mode = 2;
        s.data.layers.push_back(inverse(s.data.base));
        check(source(s.data).pixel(0, 0) == Pixel::rgba8(0, 0, 0),
              "mode2 fresh white A0 uses mapped present-sample arithmetic even at density0");
        s = sample(kind);
        s.data.layers[0].common.opacity_mode = 2;
        s.data.layers[0].common.width = 1;
        s.data.layers[0].common.height = 1;
        const auto all = source(s.data);
        check(all.pixel(s.data.base.width() - 1, s.data.base.height() - 1) ==
                  (kind < 2 ? Pixel{} : Pixel::rgba8(255, 255, 255)),
              "mode2 direct temporary covers page blanks but Ruler/Shape remain owner-cache bounded");
    }
    s = sample(6);
    s.data.layers[0].common.opacity = 0;
    check(source(s.data).pixel(s.x, s.y) == Pixel::rgba8(0, 0, 255, 0),
          "single Select root-copy writes latent LC/Face RGB at density0");
    s.data.layers.push_back(text(false));
    check(source(s.data).pixel(s.x, s.y) == Pixel{},
          "additional empty Text disables copy while density0 still participates in owner counting");
}
void rows() {
    auto s = sample(6);
    s.data.layers[0].common.opacity = 50;
    auto cache = source(s.data);
    LightTableRow row;
    row.id = 1;
    row.source = std::make_shared<const Raster>(cache);
    row.options.effective_opacity_percent = 50;
    check(cache.pixel(16, 16) == Pixel::rgba8(0, 0, 255, 64) &&
              LightTableScene(std::span(&row, 1)).render({0, 0, 32, 24}).pixel(16, 16) ==
                  PreviewPixel{223, 223, 255, 32},
          "owner50 first scales cache alpha to64; later SeeThrough row50 gives32 with its own RGB complement");
    s.data.layers[0].common.opacity_mode = 2;
    s.data.layers[0].common.opacity = 0;
    row.source = std::make_shared<const Raster>(source(s.data));
    check(LightTableScene(std::span(&row, 1)).render({0, 0, 32, 24}).pixel(16, 16) == PreviewPixel{128, 128, 255, 127},
          "opaque owner forces only source density100; separate row50 still scales the finished opaque source");
}
void failures() {
    for (int kind = 0; kind < 7; ++kind) {
        auto s = sample(kind);
        s.data.layers[0].common.opacity = 0;
        s.data.layers[0].planes[0].common.flags[1] = 0;
        s.data.layers[0].planes[0].specific = {0xff};
        rejects([&] { source(s.data); }, "density0 does not bypass malformed hidden graph admission");
        for (int mode : {0, 6}) {
            s = sample(kind);
            s.data.layers[0].common.opacity_mode = mode;
            rejects([&] { source(s.data); }, "owner modes outside the bounded numeric1..5 profile reject");
        }
        if (kind != 5) {
            s = sample(kind);
            s.data.layers[0].common.opacity = 101;
            rejects([&] { source(s.data); }, "nonmaterial owner density outside0..100 rejects");
        }
    }
    auto s = sample(4);
    s.data.layers[0].common.opacity = 0;
    const auto wire = encode_cel(s.data);
    std::stop_source late;
    cancel_on_tile = &late;
    rejects(
        [&] {
            prepare_light_table_source(s.data, LightTableSourceMode::All, LightTableTextFonts::Platform,
                                       LightTableVectorQuality::AA2, late.get_token());
        },
        "density0 still performs complete redraw and observes late tile cancellation");
    cancel_on_tile = nullptr;
    check(late.stop_requested() && encode_cel(s.data) == wire, "cancelled density0 source preserves bytes");
    for (int kind : {0, 1}) {
        s = sample(kind);
        s.data.layers[0].common.opacity_mode = 2;
        s.data.layers[0].runtime_vector_cache_present = false;
        check(source(s.data).pixel(s.x, s.y) == Pixel{},
              "mode2 null Ruler/Shape cache still skips before opaque transfer");
    }
    for (int kind : {2, 3, 4, 5, 6}) {
        s = sample(kind);
        s.data.layers[0].common.opacity_mode = 2;
        s.data.layers[0].runtime_vector_cache_present = false;
        rejects([&] { source(s.data); }, "mode2 direct redraw retains safe absent-carrier refusal");
    }
}
}  // namespace
void observe_raster_tile(std::size_t n) {
    if (cancel_on_tile && n == 262144) {
        auto* s = cancel_on_tile;
        cancel_on_tile = nullptr;
        s->request_stop();
    }
}
void* operator new(std::size_t n) {
    observe_raster_tile(n);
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
int main() {
    try {
        lazy();
        TextFontBackend fonts;
        copy_and_scope();
        rows();
        failures();
        std::cout << checks << " vector reference opacity CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
