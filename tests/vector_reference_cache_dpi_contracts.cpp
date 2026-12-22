#include "vector_document_geometry_fixture.hpp"
#include "retas/light_table.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/layer_plane.hpp"
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_tile{};
std::size_t cancel_size{};
bool forbid_tiles{}, attempted_tile{};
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
Raster source(const DocumentData& d, LightTableVectorQuality q = LightTableVectorQuality::Normal1,
              std::stop_token stop = {}) {
    return prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform, q, stop);
}
std::array<int, 2> ink(bool shape) {
    return shape ? std::array{16, 12} : std::array{32, 16};
}
DocumentData sample(bool shape, int depth = 32, double dpi = 288) {
    auto d = decode_cel(shape ? vector_shape_render_fixture(depth) : vector_ruler_render_fixture(depth));
    auto& l = d.layers[0];
    l.common.resolution = dpi;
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
    return d;
}
DocumentData matching(DocumentData d) {
    d.base = make_document(d.base.width(), d.base.height(), 32, d.layers[0].common.resolution).base;
    return d;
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
std::array<double, 18> dpis() {
    return {1.984375,
            4.5,
            9,
            18,
            36,
            72,
            216,
            288,
            432,
            576,
            1152,
            2304,
            4608,
            9216,
            std::nextafter(144.0, 0.0),
            std::nextafter(144.0, 1000.0),
            std::nextafter(288.0, 0.0),
            std::nextafter(1152.0, 2000.0)};
}
void dispatch() {
    for (bool shape : {false, true})
        for (int depth : {32, 64})
            for (double dpi : dpis())
                for (int mode : {1, 2, 3, 4, 5})
                    for (int density : {0, 1, 50, 100})
                        for (auto quality : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2}) {
                            auto d = sample(shape, depth, dpi);
                            const auto at = ink(shape);
                            auto& l = d.layers[0];
                            l.common.opacity_mode = mode;
                            l.common.opacity = density;
                            l.runtime_vector_cache_extent = {4, 5, 6, 7};
                            const auto wire = encode_cel(d);
                            const auto out = source(d, quality);
                            check(
                                out.depth == 32 && out.resolution == 144 && out.pixel(at[0], at[1]) == Pixel{} &&
                                    out.pixel(0, 0) == Pixel{},
                                "all admitted nonmatching DPI selectors skip resolved32/64 caches in both qualities and every scalar mode");
                            check(encode_cel(d) == wire && l.runtime_vector_cache_extent == Rect{4, 5, 6, 7},
                                  "mixed-DPI source leaves archived geometry/materials and runtime extent unchanged");
                        }
    for (bool shape : {false, true})
        for (int depth : {32, 64})
            for (double dpi : {72.0, 216.0, 288.0, 576.0, 1152.0, 2304.0}) {
                auto d = sample(shape, depth, dpi);
                const auto at = ink(shape);
                check(
                    source(matching(d)).pixel(at[0], at[1]) == Pixel::rgba8(0, 0, 255, 128) &&
                        source(d).pixel(at[0], at[1]) == Pixel{},
                    "same actual owner context has real colored matching-DPI control while document-only DPI mismatch skips transfer");
                d.layers[0].common.x = 2;
                d.layers[0].common.y = -1;
                d.layers[0].common.opacity = 0;
                d.layers[0].common.opacity_mode = 2;
                d.layers.push_back(inverse(d.base));
                check(source(d).pixel(at[0] + 2, at[1] - 1) == Pixel{} && source(d).pixel(0, 0) == Pixel{},
                      "raw XY and opaque inverse cache cannot synthesize nonmatching-DPI color or blank fill");
                for (bool dga : {false, true}) {
                    d.dga = dga;
                    check(source(decode_cel(encode_cel(d))).same_pixels(source(d)),
                          "CEL/DGA transports actual cached-owner DPI before native no-write dispatch");
                }
            }
    auto d = sample(true);
    d.layers[0].planes[0].common.flags[1] = 0;
    d.layers.push_back(inverse(d.base));
    check(source(d).pixel(0, 0) == Pixel{},
          "sole empty Shape retains global copy but default-DPI skip leaves white A0 without mapped RGB");
    d.layers[0].common.resolution = 144;
    check(source(d).pixel(0, 0) == Pixel::rgba8(0, 0, 0, 0),
          "same-DPI empty Shape copy consumes inverse tables and preserves distinct black A0");
    d.layers[0].common.opacity_mode = 2;
    check(source(d).pixel(0, 0) == Pixel::rgba8(0, 0, 0), "same-DPI opaque blank is black A255");
    d.layers[0].common.resolution = 288;
    check(source(d).pixel(0, 0) == Pixel{}, "global copy and opaque mode cannot bypass nonmatching-DPI dispatch");
    for (bool shape : {false, true}) {
        d = sample(shape, 64, 2);
        d.base = make_document(64, 32, 32, 1).base;
        check(source(d).pixel(0, 0) == Pixel{},
              "curve preparation uses actual ownerDPI2 rather than invalid curve-step at targetDPI1");
    }
}
void resources() {
    for (bool shape : {false, true})
        for (int depth : {32, 64})
            for (double dpi : {72.0, 288.0}) {
                auto d = sample(shape, depth, dpi);
                const auto wire = encode_cel(d);
                for (bool hidden : {false, true}) {
                    auto scene = d;
                    scene.layers[0].planes[0].common.flags[1] = !hidden;
                    const auto scene_wire = encode_cel(scene);
                    std::stop_source stop;
                    cancel_size = depth == 64 ? 524288 : 262144;
                    cancel_on_tile = &stop;
                    PreviewOptions o;
                    o.reference_source = o.reference_platform_text_fonts = true;
                    o.reference_stop = stop.get_token();
                    rejects(
                        [&] { PreviewScene prepared(scene, nullptr, {}, o); },
                        "real mixed-DPI cache or final blank tile allocation stop rejects scene preparation before no-op publication");
                    cancel_on_tile = nullptr;
                    check(stop.stop_requested() && encode_cel(d) == wire && encode_cel(scene) == scene_wire,
                          "actual cache allocation cancellation fires and preserves original source bytes");
                }
                auto bad = d;
                bad.layers[0].planes[0].common.flags[1] = 0;
                bad.layers[0].planes[0].specific = {0xff};
                bad.layers[0].runtime_vector_cache_present = false;
                rejects([&] { source(bad); }, "mixed-DPI null cache retains complete hidden graph admission");
                bad = d;
                if (shape) {
                    auto a = decode_vector_shape_archive(bad.layers[0]);
                    a.paint.base.lines[0].value.half_width_bits = 0x7fc12345;
                    bad.layers[0].specific = encode_vector_shape_archive(a);
                } else {
                    auto a = decode_vector_ruler_archive(bad.layers[0]);
                    a.base.lines[0].value.half_width_bits = 0x7fc12345;
                    bad.layers[0].specific = encode_vector_ruler_archive(a);
                }
                bad.layers[0].planes[0].common.flags[1] = 0;
                rejects([&] { source(bad); }, "default no-write still validates hidden numeric profiles");
                bad = d;
                PreviewOptions exhausted;
                exhausted.reference_source = exhausted.reference_platform_text_fonts = true;
                exhausted.resources = {std::uint64_t(PTRDIFF_MAX), 0};
                forbid_tiles = true;
                attempted_tile = false;
                bool limited{};
                try {
                    PreviewScene scene(bad, nullptr, {}, exhausted);
                } catch (const std::length_error&) {
                    limited = true;
                }
                forbid_tiles = false;
                check(limited && !attempted_tile, "owner cache byte overflow precedes mixed-DPI tile allocation");
            }
    for (bool shape : {false, true}) {
        auto d = sample(shape, 64);
        PreviewOptions o;
        o.reference_source = o.reference_platform_text_fonts = true;
        std::array<std::uint64_t, 2> word{}, byte{};
        PreviewScene(d, nullptr, {}, o).render_layers({0, 0, 1, 1}, word);
        PreviewScene(sample(shape, 32), nullptr, {}, o).render_layers({0, 0, 1, 1}, byte);
        check(word[0] >= byte[0] + 262144,
              "nonmatching cache still reserves eight-byte backing in cumulative source costs");
        auto two = d;
        two.layers.push_back(d.layers[0]);
        for (bool storage : {false, true}) {
            o.resources = storage ? std::array<std::uint64_t, 2>{std::uint64_t(PTRDIFF_MAX) - word[0] - 1, 0}
                                  : std::array<std::uint64_t, 2>{0, UINT64_MAX - word[1] - 1};
            PreviewScene(d, nullptr, {}, o).render_layers({0, 0, 1, 1});
            rejects([&] { PreviewScene prepared(two, nullptr, {}, o); },
                    "two no-op cached owners retain preceding storage/work ledger");
        }
        for (double invalid : {0.0, -144.0, 1.0, std::nextafter(1.984375, 0.0), 4261412864.0, 1e308,
                               std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
            auto bad = d;
            bad.layers[0].common.resolution = invalid;
            rejects([&] { source(bad); },
                    "finite-positive terminal ratios still require the existing native curve-step/context certificate");
        }
        for (double invalid :
             {0.0, -144.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
            auto bad = d;
            bad.base.dpi = invalid;
            rejects([&] { source(bad); },
                    "target DPI remains finite positive in both explicit Scene and source routes");
        }
        rejects([&] { prepare_light_table_source(d); },
                "None/model source profile keeps its independent same-DPI admission");
    }
    for (int depth : {1, 32, 64})
        for (bool compressed : {false, true}) {
            auto d = decode_cel(vector_shape_texture_fixture(64, depth, compressed));
            d.layers[0].common.resolution = 72;
            const auto wire = encode_cel(d);
            check(source(matching(d)).pixel(16, 12) == (depth == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(0, 255, 0)) &&
                      source(d).pixel(16, 12) == Pixel{},
                  "real raw/compressed materials are fully prepared before nonmatching WORD cache skip");
            check(encode_cel(d) == wire, "mixed-DPI material preparation preserves archived source");
        }
    auto d = decode_cel(vector_shape_texture_fixture(64, 32, true));
    d.layers[0].common.resolution = 72;
    const auto wire = encode_cel(d);
    std::stop_source stop;
    cancel_size = 262144;
    cancel_on_tile = &stop;
    rejects([&] { source(d, LightTableVectorQuality::Normal1, stop.get_token()); },
            "mixed-DPI no-op still reaches embedded source32 Texture allocation cancellation");
    cancel_on_tile = nullptr;
    check(stop.stop_requested() && encode_cel(d) == wire, "Texture cancellation preserves compressed source bytes");
    auto a = decode_vector_shape_archive(d.layers[0]);
    a.paint.textures[0].value = {1, 2, 3};
    d.layers[0].specific = encode_vector_shape_archive(a);
    d.layers[0].runtime_vector_cache_present = false;
    d.layers[0].planes[0].common.flags[1] = 0;
    rejects([&] { source(d); }, "hidden null mixed-DPI Shape still certifies malformed deferred Texture");
}
void rows_without_fonts() {
    for (bool shape : {false, true}) {
        const auto d = sample(shape, 64);
        const auto image = source(d);
        LightTableRow row;
        row.id = 1;
        row.source = std::make_shared<const Raster>(image);
        for (auto mode : {PreviewReferenceMode::Color, PreviewReferenceMode::Monotone, PreviewReferenceMode::Halftone})
            for (bool through : {false, true}) {
                row.options.mode = mode;
                row.options.see_through = through;
                row.options.effective_opacity_percent = 50;
                LightTableScene scene(std::span(&row, 1));
                check(scene.render({0, 0, 64, 32}).pixel(16, 16) == PreviewPixel{255, 255, 255, 0},
                      "actual row kernel leaves target untouched for mixed-DPI A0 source in every row mode");
            }
    }
}
void core() {
    dispatch();
    resources();
    rows_without_fonts();
}
void fonts_and_root() {
    TextFontBackend fonts;
    auto baseline_doc = make_document(64, 32);
    baseline_doc.layers = {text()};
    const auto baseline = source(baseline_doc);
    for (bool shape : {false, true})
        for (bool cache : {false, true}) {
            auto d = baseline_doc;
            auto l = sample(shape, 64).layers[0];
            l.runtime_vector_cache_present = cache;
            d.layers.insert(d.layers.begin(), l);
            const auto result = source(d);
            check(result.same_pixels(source(d, LightTableVectorQuality::AA2)),
                  "cached source DPI/defaultskip stays independent of direct-vector quality");
            LightTableRow row;
            row.id = 1;
            row.source = std::make_shared<const Raster>(result);
            row.options.see_through = false;
            row.options.effective_opacity_percent = 50;
            const auto rows = LightTableScene(std::span(&row, 1)).render({0, 0, 64, 32});
            bool ink_found{};
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 64; ++x)
                    if (baseline.pixel(x, y).a) {
                        ink_found = true;
                        check(baseline.pixel(x, y) == Pixel::rgba8(137, 145, 154, 127),
                              "real Text50 sole source retains raw global-copy literal");
                        check(
                            result.pixel(x, y) ==
                                (shape ? Pixel::rgba8(18, 34, 52, 127) : Pixel::rgba8(137, 145, 154, 127)),
                            "mixed-DPI Shape still counts and forces whole-source straight while Ruler remains excluded from root count");
                        check(rows.pixel(x, y) ==
                                  (shape ? PreviewPixel{196, 200, 205, 255} : PreviewPixel{226, 228, 230, 255}),
                              "separate row50 follows source root finish with independent integer rounding");
                    }
            check(ink_found, "real platform Text contributes to root/row distinction");
        }
}
}  // namespace
void observe_raster_tile(std::size_t n) {
    if (n == 262144 || n == 524288) {
        if (forbid_tiles) {
            attempted_tile = true;
            throw std::bad_alloc();
        }
        if (cancel_on_tile && n == cancel_size) {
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
        core();
        fonts_and_root();
        std::cout << checks << " vector reference cache DPI CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        forbid_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
