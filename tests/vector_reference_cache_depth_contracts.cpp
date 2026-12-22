#include "vector_document_geometry_fixture.hpp"
#include "retas/light_table.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/layer_plane.hpp"
#include "retas/vector_ruler_render.hpp"
#include "retas/vector_shape_render.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_word_tile{};
bool forbid_word_tiles{}, attempted_word_tile{};
constexpr std::uint64_t blue = 0x8000ffff00000000ull;
void check(bool value, const char* why) {
    ++checks;
    if (!value)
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
DocumentData sample(bool shape, int depth = 64) {
    auto d = decode_cel(shape ? vector_shape_render_fixture(depth) : vector_ruler_render_fixture(depth));
    auto& l = d.layers[0];
    if (shape) {
        auto a = decode_vector_shape_archive(l);
        a.paint.base.lines[0].value.color = 0;
        a.paint.faces[0].value.color = blue;
        l.specific = encode_vector_shape_archive(a);
    } else {
        auto a = decode_vector_ruler_archive(l);
        a.base.lines[0].value.color = blue;
        l.specific = encode_vector_ruler_archive(a);
        l.planes[0].common.color = blue;
    }
    return decode_cel(encode_cel(d));
}
std::array<int, 2> ink(bool shape) {
    return shape ? std::array<int, 2>{16, 12} : std::array<int, 2>{32, 16};
}
Raster source(const DocumentData& d, LightTableVectorQuality q = LightTableVectorQuality::Normal1) {
    return prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform, q, {});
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

    for (bool shape : {false, true}) {
        auto d = sample(shape);
        const auto at = ink(shape);
        const VectorRenderContext context{
            d.layers[0].common.width, d.layers[0].common.height, 64, d.base.dpi, 16, {}, std::nullopt, 2};
        const auto cache = shape ? render_vector_shape_geometries(decode_vector_shape_geometries(d.layers[0]), context)
                                 : render_vector_ruler_geometries(decode_vector_ruler_geometries(d.layers[0]), context);
        check(cache.depth == 64 && cache.pixel(at[0], at[1]) == Pixel{0, 0, 65535, 32768},
              "owner64 normal2 cache retains full WORD material before LightTable transfer");
        for (auto quality : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2})
            for (int mode : {1, 2, 3, 4, 5})
                for (int percent : {0, 1, 50, 100}) {
                    auto& l = d.layers[0];
                    l.common.opacity = percent;
                    l.common.opacity_mode = mode;
                    l.runtime_vector_cache_extent = {4, 5, 6, 7};
                    const auto wire = encode_cel(d);
                    const auto out = source(d, quality);
                    // Native64DE10: As16*(257*D8+1)>>24, with D8=0,3,127,255.
                    const unsigned alpha = mode == 2       ? 255
                                           : percent == 0  ? 0
                                           : percent == 1  ? 1
                                           : percent == 50 ? 63
                                                           : 128;
                    auto expected = Pixel::rgba8(0, 0, 255, alpha);
                    if (!shape && !alpha)
                        expected = {};
                    check(out.depth == 32 && out.pixel(at[0], at[1]) == expected,
                          "resolved WORD cache uses64-to32 density arithmetic rather than target32 redraw alpha");
                    check(encode_cel(d) == wire && l.runtime_vector_cache_extent == Rect{4, 5, 6, 7},
                          "WORD reference preparation preserves native bytes and runtime extents");
                }
        d = sample(shape);
        d.layers[0].common.opacity = 50;
        const auto word = source(d);
        d = sample(shape, 32);
        d.layers[0].common.opacity = 50;
        check(word.pixel(at[0], at[1]).a == 63 * 257 && source(d).pixel(at[0], at[1]).a == 64 * 257,
              "WORD A32768 density50 gives63 while separate BYTE A128 gives64");
        d = sample(shape);
        if (shape) {
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.paint.faces[0].value.color = 0x8000ffffffffffffull;
            d.layers[0].specific = encode_vector_shape_archive(a);
        } else
            d.layers[0].planes[0].common.color = 0x8000ffffffffffffull;
        d.layers[0].common.opacity_mode = 5;
        check(source(d).pixel(at[0], at[1]) == Pixel::rgba8(255, 255, 255, 128),
              "owner5 keeps white WORD cache pigment because the fresh carrier child is mode1");
    }
}
void terminals_and_rows() {
    for (bool shape : {false, true}) {
        auto d = sample(shape);
        const auto at = ink(shape);
        d.layers[0].common.opacity = 0;
        if (!shape)
            d.layers.push_back(text(false));
        check(source(d).pixel(at[0], at[1]) == Pixel::rgba8(0, 0, 255, 0),
              "global copy preserves WORD cache RGB even when outer density quantizes alpha to0");
        d.layers.push_back(inverse(d.base));
        check(source(d).pixel(at[0], at[1]) == Pixel::rgba8(255, 255, 0, 0) &&
                  source(d).pixel(0, 0) == Pixel::rgba8(0, 0, 0, 0),
              "WORD cache Adjust maps once before typed copy, including dense fresh white A0");
        d = sample(shape);
        d.layers[0].common.opacity = 0;
        d.layers[0].common.opacity_mode = 2;
        d.layers.push_back(inverse(d.base));
        check(source(d).pixel(0, 0) == Pixel::rgba8(0, 0, 0),
              "WORD opaque present blank uses mapped white and ignores cache alpha/density");
        d = sample(shape);
        d.layers[0].common.x = 2;
        d.layers[0].common.y = -1;
        check(source(d).pixel(at[0] + 2, at[1] - 1) == Pixel::rgba8(0, 0, 255, 128),
              "WORD cache raw owner XY transfers once after owner-local rendering");
        d.layers[0].common.width = d.layers[0].common.height = 1;
        check(source(d).pixel(at[0] + 2, at[1] - 1) == Pixel{},
              "WORD existing cache remains owner-sized rather than document redraw");
        d = sample(shape);
        d.layers[0].common.opacity = 50;
        auto cache = source(d);
        LightTableRow row;
        row.id = 1;
        row.source = std::make_shared<const Raster>(cache);
        row.options.effective_opacity_percent = 50;
        const LightTableScene scene(std::span(&row, 1));
        check(scene.render({0, 0, d.base.width(), d.base.height()}).pixel(at[0], at[1]) ==
                  PreviewPixel{224, 224, 255, 31},
              "separate SeeThrough row50 follows WORD source alpha63 and yields31");
        const auto rows = scene.render_rows(Raster(d.base.width(), d.base.height(), 32, d.base.dpi),
                                            {0, 0, d.base.width(), d.base.height()});
        check(light_table_cache_behind(Raster(d.base.width(), d.base.height(), 32, d.base.dpi), rows,
                                       {0, 0, d.base.width(), d.base.height()})
                      .pixel(at[0], at[1]) == Pixel::rgba8(224, 224, 255, 31),
              "WORD source reaches actual row/cache composition without another alpha multiply");
        d = sample(shape);
        d.dga = true;
        check(source(decode_cel(encode_cel(d))).same_pixels(source(d)),
              "DGA owner64 retains its existing-cache reference behavior");
        d.layers.push_back(text());
        check(source(d).same_pixels(source(d, LightTableVectorQuality::AA2)),
              "actual Text/root composition and WORD caches are independent of direct-vector quality");
    }
    for (bool shape : {false, true}) {
        auto edge = sample(shape);
        edge.base.lengths[0] = {257, 0, 144};
        edge.base.lengths[1] = {257, 0, 144};
        edge.layers[0].common.width = edge.layers[0].common.height = 257;
        edge.layers[0].planes[0].common.flags[1] = 0;
        if (!shape)
            edge.layers.push_back(text(false));
        edge.layers.push_back(inverse(edge.base));
        check(source(edge).pixel(256, 256) == Pixel::rgba8(0, 0, 0, 0),
              "fully hidden WORD cache initializes fresh white A0 in the last logical edge block before mapped copy");
        edge.layers[0].common.opacity_mode = 2;
        check(source(edge).pixel(256, 256) == Pixel::rgba8(0, 0, 0),
              "empty WORD edge block uses opaque present mapped-white arithmetic");
    }
    auto d = make_document(64, 32);
    d.layers = {text()};
    const auto baseline = source(d);
    auto l = sample(false).layers[0];
    l.common.width = l.common.height = 1;
    l.common.opacity_mode = 2;
    l.common.opacity = 0;
    d.layers.insert(d.layers.begin(), l);
    const auto mixed = source(d);
    bool seen{};
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x)
            if (baseline.pixel(x, y).a) {
                seen = true;
                check(mixed.pixel(x, y) == baseline.pixel(x, y) &&
                          mixed.pixel(x, y) == Pixel::rgba8(137, 145, 154, 127),
                      "WORD Ruler opaque ignores copy only locally and preserves global raw Text outside its extent");
            }
    check(seen, "real Text contributes outside the small WORD Ruler");
}
void materials() {
    for (int depth : {1, 32, 64})
        for (bool compressed : {false, true}) {
            auto d = decode_cel(vector_shape_texture_fixture(64, depth, compressed));
            const auto wire = encode_cel(d);
            check(source(d).pixel(16, 12) == (depth == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(0, 255, 0)),
                  "WORD Shape cache samples actual raw/compressed1/32/64-bit Texture before typed32 transfer");
            check(encode_cel(d) == wire, "WORD Texture preparation preserves encoded source");
        }
    auto d = decode_cel(vector_shape_gradation_fixture(64));
    // Raw AA2 x256/264 samples average to WORD31743/33791 before narrowing.
    const VectorRenderContext ctx{32, 32, 64, 144, 16, {}, std::nullopt, 2};
    check(render_vector_shape_geometries(decode_vector_shape_geometries(d.layers[0]), ctx).pixel(16, 12) ==
              Pixel{31743, 0, 33791, 65535},
          "WORD Shape gradient retains independent AA2 material precision before transfer");
    check(source(d).pixel(16, 12) == Pixel::rgba8(123, 0, 131),
          "WORD Shape gradient enters the resolved-cache transfer");
    for (bool shape : {false, true})
        for (unsigned kind : {0u, 1u, 2u, 3u, 4u}) {
            d = decode_cel(shape ? vector_shape_profile_fixture(64, kind) : vector_ruler_profile_fixture(64, kind));
            check(source(d).same_pixels(source(d, LightTableVectorQuality::AA2)),
                  "saved WORD endpoint profiles retain the separate normal2 cache policy");
        }
}
void failures() {
    for (bool shape : {false, true}) {
        auto d = sample(shape);
        const auto wire = encode_cel(d);
        const auto at = ink(shape);
        d.layers[0].runtime_vector_cache_present = false;
        check(source(d).pixel(at[0], at[1]) == Pixel{},
              "null WORD cache skips after complete admission even in opaque mode");
        d.layers[0].common.opacity_mode = 2;
        check(source(d).pixel(at[0], at[1]) == Pixel{}, "opaque WORD null cache does not synthesize white pixels");
        d.layers[0].planes[0].common.flags[1] = 0;
        d.layers[0].planes[0].specific = {0xff};
        rejects([&] { source(d); }, "null WORD cache cannot bypass malformed hidden graph admission");
        d = sample(shape);
        std::stop_source late;
        cancel_on_word_tile = &late;
        rejects(
            [&] {
                prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform,
                                           late.get_token());
            },
            "WORD tile allocation cancellation rejects the private source");
        cancel_on_word_tile = nullptr;
        check(late.stop_requested() && encode_cel(d) == wire,
              "WORD cancellation fired on524288-byte cache tile and preserves bytes");
        PreviewOptions o;
        o.reference_source = true;
        o.reference_platform_text_fonts = true;
        std::array<std::uint64_t, 2> charge64{}, charge32{};
        PreviewScene(d, nullptr, {}, o).render_layers({0, 0, 1, 1}, charge64);
        auto narrow = sample(shape, 32);
        PreviewScene(narrow, nullptr, {}, o).render_layers({0, 0, 1, 1}, charge32);
        check(charge64[0] >= charge32[0] + 262144,
              "WORD cache cost reserves eight-byte tiles rather than BYTE cache storage");
        auto two = d;
        two.layers.push_back(d.layers[0]);
        for (bool storage : {false, true}) {
            o.resources = storage ? std::array<std::uint64_t, 2>{std::uint64_t(PTRDIFF_MAX) - charge64[0] - 1, 0}
                                  : std::array<std::uint64_t, 2>{0, UINT64_MAX - charge64[1] - 1};
            PreviewScene(d, nullptr, {}, o).render_layers({0, 0, 1, 1});
            rejects([&] { PreviewScene scene(two, nullptr, {}, o); },
                    "WORD cache admission shares preceding storage/work");
        }
        d.layers[0].common.resolution = 0;
        rejects([&] { source(d); }, "WORD cache retains finite-positive owner DPI admission");
    }
    auto d = decode_cel(vector_shape_texture_fixture(64, 32, true));
    PreviewOptions o;
    o.reference_source = true;
    o.reference_platform_text_fonts = true;
    o.resources = {std::uint64_t(PTRDIFF_MAX) - 1, 0};
    forbid_word_tiles = true;
    attempted_word_tile = false;
    bool limited{};
    try {
        PreviewScene scene(d, nullptr, {}, o);
    } catch (const std::length_error&) {
        limited = true;
    }
    forbid_word_tiles = false;
    check(limited && !attempted_word_tile,
          "WORD Shape refuses insufficient aggregate storage before Texture/cache tile allocation");
}
}  // namespace
void observe_raster_tile(std::size_t n) {
    if (n == 524288) {
        if (forbid_word_tiles) {
            attempted_word_tile = true;
            throw std::bad_alloc();
        }
        if (cancel_on_word_tile) {
            auto* s = cancel_on_word_tile;
            cancel_on_word_tile = nullptr;
            s->request_stop();
        }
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
        terminals_and_rows();
        materials();
        failures();
        std::cout << checks << " vector reference cache depth CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_word_tile = nullptr;
        forbid_word_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
