#include "vector_document_geometry_fixture.hpp"
#include "retas/light_table.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/layer_plane.hpp"
#include "../src/canvas/paint_owner_render.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_tile{};
bool forbid_tiles{}, attempted_tile{};
constexpr std::array<unsigned, 5> families{0x22100000, 0x24400000, 0x20000200, 0x21200000, 0x20800000};
constexpr std::uint64_t blue = 0x80ffffff00ff00ffull;  // Distinct low bytes, high BYTEs blue/A128.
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
bool paint(unsigned family) {
    return family == 0x21200000 || family == 0x20800000;
}
Raster source(const DocumentData& d, LightTableVectorQuality q = LightTableVectorQuality::Normal1) {
    return prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform, q, {});
}
DocumentData sample(unsigned family, unsigned alias = 0x21210001) {
    auto d = decode_cel(paint(family) ? vector_paint_fixture(64, family)
                                      : vector_stored_line_fixture(64, 2, false, false, true, family, alias));
    auto& l = d.layers[0];
    if (paint(family)) {
        auto a = decode_vector_paint_archive(l);
        a.faces[0].value.color = blue;
        l.specific = encode_vector_paint_archive(a);
    } else {
        auto a = decode_vector_line_archive(l);
        a.lines[0].value.color = blue;
        l.specific = encode_vector_line_archive(a);
    }
    // Exercise the native file's metadata before any runtime-only markers.
    return decode_cel(encode_cel(d));
}
std::array<int, 2> ink(unsigned family) {
    return paint(family) ? std::array<int, 2>{16, 16} : std::array<int, 2>{16, 8};
}
Raster compare32(const DocumentData& d, LightTableVectorQuality q) {
    const auto wire = encode_cel(d);
    auto narrow = d;
    narrow.layers[0].common.depth = 32;
    auto result = source(d, q);
    check(d.layers[0].common.depth == 64 && result.depth == 32 && result.width == d.base.width() &&
              result.height == d.base.height(),
          "serialized owner64 redraws a document-sized target32 source");
    check(result.same_pixels(source(narrow, q)),
          "owner64 metadata does not select WORD scratch, material or typed transfer");
    check(encode_cel(d) == wire, "owner64 source preserves native graph and metadata bytes");
    return result;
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
Layer text() {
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
    t.text = ascii("Hg");
    t.font_name = ascii("Arial");
    t.font_size = 8;
    t.text_anchor = {3, 3};
    t.text_color = 0x00332211;
    p.specific = encode_text_parameters(t);
    l.planes.push_back(p);
    return l;
}
void lazy() {

    for (auto family : families)
        for (auto quality : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2}) {
            auto d = sample(family);
            const auto at = ink(family);
            const auto out = compare32(d, quality);
            check(out.pixel(at[0], at[1]) == Pixel::rgba8(0, 0, 255, 128),
                  "owner64 solid LC/Face takes high BYTEs without promoting low WORD bytes");
            for (int mode : {1, 2, 3, 4, 5})
                for (int density : {0, 1, 50, 100}) {
                    d.layers[0].common.opacity_mode = mode;
                    d.layers[0].common.opacity = density;
                    constexpr std::array<unsigned, 4> alpha{0, 2, 64, 128};
                    const unsigned a = mode == 2              ? 255
                                       : family == 0x21200000 ? 128
                                                              : alpha[density == 0    ? 0
                                                                      : density == 1  ? 1
                                                                      : density == 50 ? 2
                                                                                      : 3];
                    check(source(d, quality).pixel(at[0], at[1]) == Pixel::rgba8(0, 0, 255, a),
                          "owner64 still applies one owner scalar terminal and Paint212 density override");
                }
        }
}
void materials() {
    for (auto quality : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2}) {
        for (auto family : {0x22100000u, 0x24400000u, 0x20000200u})
            for (auto alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
                auto d = sample(family, alias);
                check(compare32(d, quality).pixel(16, 8) == Pixel::rgba8(0, 0, 255, 128),
                      "owner64 uses all four independently framed Pure/Vert grammars");
            }
        for (auto family : {0x21200000u, 0x20800000u}) {
            for (auto alias : {0x22100001u, 0x22100002u}) {
                auto d = sample(family);
                d.layers[0].planes[0].family = alias;
                check(compare32(d, quality).pixel(16, 16) == Pixel::rgba8(0, 0, 255, 128),
                      "owner64 admits both Face aliases in target32");
            }
            for (auto alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
                auto d = decode_cel(encode_cel(vector_paint_line_fixture(64, family, alias)));
                (void)compare32(d, quality);
            }
            for (int depth : {1, 32, 64})
                for (bool compressed : {false, true}) {
                    auto d = decode_cel(
                        vector_paint_fixture(64, family, 0, 0, 4, vector_shape_texture_leaf(depth, compressed)));
                    check(compare32(d, quality).pixel(16, 12) ==
                              (depth == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(0, 255, 0)),
                          "owner64 embedded Texture keeps target32 sampling for raw/compressed1/32/64 sources");
                }
            auto d =
                decode_cel(vector_paint_fixture(64, family, 0, 0, 2, vector_gradient_leaf(), vector_material_nodes()));
            check(compare32(d, quality).pixel(16, 12) == Pixel::rgba8(0, 0, 255),
                  "owner64 gradients keep the selected target32 quality query step");
        }
    }
}
void geometry_and_rows() {
    for (auto family : families)
        for (auto quality : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2}) {
            auto d = sample(family);
            const auto at = ink(family);
            d.layers[0].common.width = d.layers[0].common.height = 1;
            d.layers[0].common.x = 2;
            d.layers[0].common.y = -1;
            d.layers[0].runtime_vector_cache_extent = {4, 5, 6, 7};
            check(compare32(d, quality).pixel(at[0] + 2, at[1] - 1) == Pixel::rgba8(0, 0, 255, 128),
                  "owner64 ignores saved owner bounds and applies raw XY once while redrawing");
            check(d.layers[0].runtime_vector_cache_extent == Rect{4, 5, 6, 7},
                  "owner64 preparation leaves external cache extent unchanged");
            d = sample(family);
            d.layers.push_back(inverse(d.base));
            const auto mapped = compare32(d, quality);
            check(mapped.pixel(at[0], at[1]) == Pixel::rgba8(255, 255, 0, 128) &&
                      mapped.pixel(0, 0) == Pixel::rgba8(0, 0, 0, 0),
                  "owner64 maps the resolved target32 cache once, including copied fresh A0");
            d.layers.push_back(text());
            (void)compare32(d, quality);
            d = sample(family);
            auto cache = compare32(d, quality);
            auto shared = std::make_shared<Raster>(cache);
            LightTableRow row;
            row.id = 1;
            row.source = shared;
            row.options.effective_opacity_percent = 50;
            const LightTableScene scene(std::span(&row, 1));
            const auto out = scene.render({0, 0, d.base.width(), d.base.height()});
            check(out.pixel(at[0], at[1]) == PreviewPixel{191, 191, 255, 64},
                  "owner64 target32 source reaches actual later row50 unchanged");
            const auto rows = scene.render_rows(Raster(d.base.width(), d.base.height(), 32, d.base.dpi),
                                                {0, 0, d.base.width(), d.base.height()});
            check(light_table_cache_behind(Raster(d.base.width(), d.base.height(), 32, d.base.dpi), rows,
                                           {0, 0, d.base.width(), d.base.height()})
                          .pixel(at[0], at[1]) == Pixel::rgba8(191, 191, 255, 64),
                  "owner64 source enters actual row/cache composition without another alpha multiply");
            shared->set_pixel(at[0], at[1], Pixel::rgba8(0, 0, 0));
            check(scene.render({0, 0, d.base.width(), d.base.height()}).pixels() == out.pixels(),
                  "owner64 prepared rows retain immutable COW backing");
            d = sample(family);
            d.dga = true;
            check(source(decode_cel(encode_cel(d)), quality).same_pixels(cache),
                  "serialized DGA owner64 preserves target32 source output");
        }
}
void failures() {
    for (auto family : families) {
        auto d = sample(family);
        const auto wire = encode_cel(d);
        d.layers[0].planes[0].common.flags[1] = 0;
        d.layers[0].planes[0].specific = {0xff};
        rejects([&] { source(d); }, "owner64 validates hidden malformed graphs");
        d = sample(family);
        d.layers[0].runtime_vector_cache_present = false;
        rejects([&] { source(d); }, "owner64 retains direct redraw absent-carrier safety");
        d = sample(family);
        std::stop_source late;
        cancel_on_tile = &late;
        rejects(
            [&] {
                prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform,
                                           LightTableVectorQuality::AA2, late.get_token());
            },
            "owner64 cancellation during private tile preparation publishes nothing");
        cancel_on_tile = nullptr;
        check(late.stop_requested() && encode_cel(d) == wire, "owner64 cancellation preserves source bytes");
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
                    "owner64 direct sources share preceding storage/work without source-depth scaling");
        }
    }
    auto d = decode_cel(vector_paint_fixture(64, 0x21200000, 0, 0, 4, vector_shape_texture_leaf(32, true)));
    const VectorRenderContext ctx{32, 24, 32, 144, 16, {}, std::nullopt, 2};
    for (auto seeds : {vector_render_detail::StoredLineCacheCosts{std::uint64_t(PTRDIFF_MAX) - 1, 0},
                       vector_render_detail::StoredLineCacheCosts{0, UINT64_MAX - 1}}) {
        forbid_tiles = true;
        attempted_tile = false;
        bool limited{};
        try {
            vector_render_detail::paint_reference_redraw(d.layers[0], ctx, seeds, {});
        } catch (const std::length_error&) {
            limited = true;
        }
        forbid_tiles = false;
        check(limited && !attempted_tile,
              "owner64 Texture refuses insufficient preceding budgets before decompression");
    }
    for (auto bytes : {vector_ruler_render_fixture(24), vector_shape_render_fixture(24)}) {
        d = decode_cel(bytes);
        rejects([&] { source(d); },
                "direct redraw admission does not relax the separate Ruler/Shape cache depth certificate");
    }
    d = sample(0x22100000);
    rejects([&] { prepare_light_table_source(d); }, "None ordinary Line display-cache depth certificate is unchanged");
}
}  // namespace
void observe_raster_tile(std::size_t n) {
    if (n == 262144 || n == 524288) {
        if (forbid_tiles) {
            attempted_tile = true;
            throw std::bad_alloc();
        }
        if (cancel_on_tile) {
            auto* s = cancel_on_tile;
            cancel_on_tile = nullptr;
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
        materials();
        geometry_and_rows();
        failures();
        std::cout << checks << " vector reference depth CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        forbid_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
