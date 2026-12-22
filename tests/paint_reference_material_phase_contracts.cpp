#include "vector_document_geometry_fixture.hpp"
#include "retas/light_table.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/layer_plane.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_tile{};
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
Raster source(const DocumentData& d, LightTableVectorQuality q = LightTableVectorQuality::Normal1) {
    return prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform, q, {});
}
Bytes gradient() {
    Writer w;
    w.u32(1);
    vector_refs(w, {0, 1});
    vector_refs(w, {-17, 0, 0});
    for (int v : {128, 128, 384, 128})
        w.i32(v);
    w.u32(0x7fc12345);
    return w.data;
}
std::vector<Bytes> stops() {
    std::vector<Bytes> out;
    for (int i : {0, 1}) {
        Writer w;
        for (auto v : i ? std::array<unsigned, 4>{0, 0, 65535, 65535} : std::array<unsigned, 4>{65535, 0, 0, 65535})
            w.u16(v);
        w.u32(i ? 0x3f800000 : 0);
        out.push_back(w.data);
    }
    return out;
}
DocumentData sample(unsigned family, int depth, bool texture, bool mixed = false, unsigned face = 0x22100001,
                    int image_depth = 32, bool compressed = false, bool scale16 = false) {
    auto leaf = texture ? vector_shape_texture_leaf(image_depth, compressed) : gradient();
    if (texture && scale16) {
        auto t = decode_vector_texture(leaf);
        t.scale_x_bits = t.scale_y_bits = 0x41800000;
        leaf = encode_vector_texture(t);
    }
    auto d = decode_cel(
        vector_paint_fixture(depth, family, 0, 0, texture ? 4 : 2, leaf, texture ? std::vector<Bytes>{} : stops()));
    if (mixed) {
        auto both = vector_paint_line_fixture(depth, family, 0x21120001);
        auto a = decode_vector_paint_archive(both.layers[0]);
        auto material = decode_vector_paint_archive(d.layers[0]);
        a.faces = material.faces;
        a.gradnodes = material.gradnodes;
        a.gradations = material.gradations;
        a.textures = material.textures;
        a.face_high_water = material.face_high_water;
        both.layers[0].specific = encode_vector_paint_archive(a);
        both.layers[0].planes[0].specific = d.layers[0].planes[0].specific;
        d = std::move(both);
    }
    d.layers[0].planes[0].family = face;
    return decode_cel(encode_cel(d));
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
    for (auto family : {0x21200000u, 0x20800000u})
        for (int depth : {32, 64})
            for (auto quality : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2})
                for (auto alias : {0x22100001u, 0x22100002u})
                    for (bool mixed : {false, true}) {
                        auto d = sample(family, depth, false, mixed, alias);
                        d.layers[0].common.x = 4;
                        const auto wire = encode_cel(d);
                        check(
                            source(d, quality).pixel(20, 12) == (quality == LightTableVectorQuality::Normal1
                                                                     ? Pixel::rgba8(63, 0, 191)
                                                                     : Pixel::rgba8(59, 0, 195)),
                            "translated reference gradient samples global target raw320/328 rather than owner-local256/264");
                        check(encode_cel(d) == wire,
                              "material query phase preserves native bytes and saved gradient axes");
                        d.layers[0].common.x = -4;
                        d.layers[0].common.y = 3;
                        check(source(d, quality).pixel(12, 15) == (quality == LightTableVectorQuality::Normal1
                                                                       ? Pixel::rgba8(191, 0, 63)
                                                                       : Pixel::rgba8(187, 0, 67)),
                              "negative X and independent Y geometry retain global horizontal gradient phase");
                        d.layers[0].common.x = d.layers[0].common.y = 0;
                        check(source(d, quality).pixel(16, 12) == (quality == LightTableVectorQuality::Normal1
                                                                       ? Pixel::rgba8(127, 0, 127)
                                                                       : Pixel::rgba8(123, 0, 131)),
                              "zero owner XY retains the no-matrix gradient path");
                    }
}
void textures() {
    for (auto family : {0x21200000u, 0x20800000u})
        for (int depth : {32, 64})
            for (auto quality : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2})
                for (bool mixed : {false, true})
                    for (int image : {1, 32, 64})
                        for (bool compressed : {false, true}) {
                            auto d = sample(family, depth, true, mixed, 0x22100001, image, compressed);
                            const auto baseline = source(d, quality);
                            check(baseline.pixel(16, 12) ==
                                      (image == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(0, 255, 0)),
                                  "zeroXY Texture retains original scale128 query without an extra context inverse");
                            d.layers[0].common.x = 4;
                            const auto wire = encode_cel(d);
                            const auto shifted = source(d, quality);
                            check(
                                shifted.pixel(20, 12) == (image == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(255, 0, 0)),
                                "nonzeroXY Texture composes N*T before truncation and repeat, rather than T*local query");
                            check(encode_cel(d) == wire,
                                  "affine Texture reference preserves encoded raw/compressed source");
                            d = sample(family, depth, true, mixed, 0x22100002, image, compressed, true);
                            const auto control = source(d, quality);
                            d.layers[0].common.x = 4;
                            check(source(d, quality).pixel(20, 12) == control.pixel(16, 12) &&
                                      control.pixel(16, 12) ==
                                          (image == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(255, 0, 0)),
                                  "scale16 Texture is a control where native N*T equals the local query");
                        }
}
void rows_and_scope() {
    for (auto family : {0x21200000u, 0x20800000u})
        for (auto quality : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2}) {
            auto d = sample(family, 64, false);
            d.layers[0].common.x = 4;
            d.layers.push_back(inverse(d.base));
            const auto mapped = source(d, quality);
            check(mapped.pixel(20, 12) == (quality == LightTableVectorQuality::Normal1 ? Pixel::rgba8(192, 255, 64)
                                                                                       : Pixel::rgba8(196, 255, 60)),
                  "one resolved-cache Adjust lookup follows corrected gradient material queries");
            d = sample(family, 64, false);
            d.layers[0].common.x = 4;
            const auto cache = source(d, quality);
            LightTableRow row;
            row.id = 1;
            row.source = std::make_shared<const Raster>(cache);
            row.options.effective_opacity_percent = 50;
            const auto out = LightTableScene(std::span(&row, 1)).render({0, 0, 32, 24});
            check(out.pixel(20, 12) == (quality == LightTableVectorQuality::Normal1 ? PreviewPixel{160, 128, 224, 127}
                                                                                    : PreviewPixel{158, 128, 226, 127}),
                  "later row50 consumes the corrected source color without moving material coordinates");
            d.dga = true;
            check(source(decode_cel(encode_cel(d)), quality).same_pixels(cache),
                  "DGA reload retains translated reference material coordinates");
        }
    for (auto bytes : {vector_shape_gradation_fixture(), vector_shape_texture_fixture()}) {
        auto d = decode_cel(bytes);
        const auto baseline = source(d);
        d.layers[0].common.x = 4;
        check(source(d).pixel(20, 12) == baseline.pixel(16, 12),
              "Shape stored-cache material remains owner-local before its independent outer XY transfer");
    }
}
void failures() {
    for (bool texture : {false, true}) {
        auto d = sample(0x21200000, 64, texture);
        d.layers[0].common.x = 4;
        const auto wire = encode_cel(d);
        std::stop_source late;
        cancel_on_tile = &late;
        rejects(
            [&] {
                prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform,
                                           LightTableVectorQuality::AA2, late.get_token());
            },
            "translated material preparation observes late private allocation cancellation");
        cancel_on_tile = nullptr;
        check(late.stop_requested() && encode_cel(d) == wire,
              "cancelled affine material preparation preserves source bytes");
        PreviewOptions o;
        o.reference_source = true;
        o.reference_platform_text_fonts = true;
        o.reference_vector_aa2 = true;
        std::array<std::uint64_t, 2> charge{};
        PreviewScene(d, nullptr, {}, o).render_layers({0, 0, 1, 1}, charge);
        auto two = d;
        two.layers.push_back(d.layers[0]);
        for (bool storage : {false, true}) {
            o.resources = storage ? std::array<std::uint64_t, 2>{std::uint64_t(PTRDIFF_MAX) - charge[0] - 1, 0}
                                  : std::array<std::uint64_t, 2>{0, UINT64_MAX - charge[1] - 1};
            PreviewScene(d, nullptr, {}, o).render_layers({0, 0, 1, 1});
            rejects([&] { PreviewScene scene(two, nullptr, {}, o); },
                    "affine material block/query planning shares preceding storage/work");
        }
        d.layers[0].planes[0].common.flags[1] = 0;
        d.layers[0].planes[0].specific = {0xff};
        rejects([&] { source(d); }, "affine publication still follows complete hidden material-graph admission");
    }
}
}  // namespace
void observe_raster_tile(std::size_t n) {
    if (cancel_on_tile && (n == 262144 || n == 524288)) {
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
        textures();
        rows_and_scope();
        failures();
        std::cout << checks << " Paint reference material phase CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
