#include "vector_document_geometry_fixture.hpp"
#include "retas/light_table.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/layer_plane.hpp"
#include "retas/cel_text_print.hpp"
#include "../src/canvas/paint_owner_render.hpp"
#include "../src/vector/render/vector_face_program.hpp"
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
unsigned tiles_before_stop{};
bool forbid_tiles{}, attempted_tile{};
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
DocumentData sample(unsigned family, int depth, double dpi, int material = 1, bool mixed = false,
                    unsigned face = 0x22100001, unsigned alias = 0x21120001, int image = 32, bool compressed = false) {
    const auto leaf = material == 4   ? vector_shape_texture_leaf(image, compressed)
                      : material == 2 ? gradient()
                                      : Bytes{};
    auto d = decode_cel(
        vector_paint_fixture(depth, family, 0, 0, material, leaf, material == 2 ? stops() : std::vector<Bytes>{}));
    if (mixed) {
        auto both = vector_paint_line_fixture(depth, family, alias);
        auto a = decode_vector_paint_archive(both.layers[0]);
        auto m = decode_vector_paint_archive(d.layers[0]);
        a.faces = m.faces;
        a.gradnodes = m.gradnodes;
        a.gradations = m.gradations;
        a.textures = m.textures;
        a.face_high_water = m.face_high_water;
        a.base.lines[0].value.color = 0xffff0000ffff0000ull;
        both.layers[0].specific = encode_vector_paint_archive(a);
        both.layers[0].planes[0].specific = d.layers[0].planes[0].specific;
        d = std::move(both);
    }
    d.layers[0].planes[0].family = face;
    d.layers[0].common.resolution = dpi;
    d.base = make_document(64, 48).base;
    return d;
}
DocumentData empty(unsigned family, int w = 64, int h = 48) {
    auto d = make_document(w, h);
    auto& l = d.layers[0];
    l.family = family;
    l.common.resolution = 288;
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    l.specific = encode_vector_paint_archive(a);
    l.planes.clear();
    Plane p;
    p.family = 0x22100001;
    p.common = l.common;
    Writer refs;
    vector_refs(refs, {});
    vector_refs(refs, {});
    vector_refs(refs, {});
    p.specific = refs.data;
    l.planes.push_back(p);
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
void solids() {
    constexpr std::array<double, 5> dpi{72, 216, 288, 432, 504};
    constexpr std::array<int, 5> x{32, 10, 8, 5, 4}, y{24, 8, 6, 4, 3};
    for (auto family : {0x21200000u, 0x20800000u})
        for (int depth : {32, 64})
            for (auto q : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2})
                for (auto face : {0x22100001u, 0x22100002u})
                    for (bool mixed : {false, true})
                        for (std::size_t i = 0; i < dpi.size(); ++i) {
                            auto d = sample(family, depth, dpi[i], 1, mixed, face);
                            auto& l = d.layers[0];
                            l.runtime_vector_cache_extent = {4, 5, 6, 7};
                            const auto wire = encode_cel(d);
                            const auto out = source(d, q);
                            check(
                                out.depth == 32 && out.resolution == 144 && out.width == 64 && out.height == 48 &&
                                    out.pixel(x[i], y[i]) == Pixel::rgba8(255, 0, 0),
                                "Paint/Select32/64 and both Face aliases redraw mixed-DPI solid into actual target32 in both qualities");
                            check(encode_cel(d) == wire && l.runtime_vector_cache_extent == Rect{4, 5, 6, 7},
                                  "mixed-DPI joint source preserves CEL bytes and runtime cache extent");
                        }
    for (auto family : {0x21200000u, 0x20800000u})
        for (auto alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u})
            for (auto q : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2}) {
                auto d = sample(family, 64, 288, 1, true, 0x22100001, alias);
                auto& l = d.layers[0];
                l.common.width = l.common.height = 1;
                l.common.x = 4;
                l.common.y = -2;
                for (auto& p : l.planes) {
                    p.common.width = 1;
                    p.common.height = 2;
                    p.common.depth = 8;
                    p.common.resolution = 17;
                    p.common.x = 999;
                    p.common.y = -999;
                    p.common.opacity = 0;
                    p.common.opacity_mode = 5;
                    p.common.color = 0xffff00000000ffffull;
                }
                check(
                    source(d, q).pixel(10, 3) == Pixel::rgba8(0, 255, 0),
                    "all four LC aliases use scaled raw ownerXY, ignoring tiny owner WH and child raster-only metadata");
                std::swap(l.planes[0], l.planes[1]);
                check(source(d, q).pixel(10, 3) == Pixel::rgba8(255, 0, 0),
                      "reversing saved mixed children changes foreground after scaled LC/Face rendering");
            }
    for (auto q : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2}) {
        auto d = sample(0x21200000, 32, 288);
        d.layers[0].common.x = -16;
        d.layers[0].common.y = -16;
        check(source(d, q).pixel(0, 0) == Pixel::rgba8(255, 0, 0), "scaled Face clips against top-left document edge");
        d = sample(0x20800000, 64, 288);
        d.base = make_document(270, 48).base;
        d.layers[0].common.x = 504;
        check(source(d, q).pixel(256, 6) == Pixel::rgba8(255, 0, 0) &&
                  source(d, q).pixel(260, 6) == Pixel::rgba8(255, 0, 0),
              "mixed-DPI Face routing crosses target256 block boundary");
    }
}
void gradients() {
    constexpr std::array<double, 3> dpi{288, 72, 216};
    constexpr std::array<int, 3> x{8, 32, 11}, shifted{10, 40, 13}, y{6, 24, 8};
    constexpr std::array<unsigned, 3> r{127, 127, 119}, b{127, 127, 135}, ar{119, 125, 113}, ab{135, 129, 141},
        sr{63, 63, 71}, sb{191, 191, 183}, sar{55, 61, 65}, sab{199, 193, 189};
    for (auto family : {0x21200000u, 0x20800000u})
        for (int depth : {32, 64})
            for (auto q : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2})
                for (bool mixed : {false, true})
                    for (std::size_t i = 0; i < dpi.size(); ++i) {
                        auto d = sample(family, depth, dpi[i], 2, mixed);
                        const bool aa = q == LightTableVectorQuality::AA2;
                        check(source(d, q).pixel(x[i], y[i]) == Pixel::rgba8(aa ? ar[i] : r[i], 0, aa ? ab[i] : b[i]),
                              "zeroXY mixed-DPI gradient queries global samples with native reciprocal staging");
                        d.layers[0].common.x = 4;
                        check(source(d, q).pixel(shifted[i], y[i]) ==
                                  Pixel::rgba8(aa ? sar[i] : sr[i], 0, aa ? sab[i] : sb[i]),
                              "translated mixed-DPI gradient retains saved axis and global target query phase");
                        d.layers[0].common.y = -2;
                        const auto wire = encode_cel(d);
                        d.dga = true;
                        check(source(decode_cel(encode_cel(d)), q).same_pixels(source(d, q)),
                              "DGA reload preserves scaled geometry and global gradient phase");
                        d.dga = false;
                        check(encode_cel(d) == wire, "material queries never rewrite saved gradient parameters");
                    }
}
void reciprocal_phase() {
    for (auto family : {0x21200000u, 0x20800000u})
        for (int depth : {32, 64})
            for (auto q : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2})
                for (bool mixed : {false, true}) {
                    auto d = sample(family, depth, 140, 2, mixed);
                    auto a = decode_vector_paint_archive(d.layers[0]);
                    Writer g;
                    g.u32(1);
                    vector_refs(g, {0, 1});
                    vector_refs(g, {-17, 0, 0});
                    for (int v : {279, 128, 280, 128})
                        g.i32(v);
                    g.u32(0x7fc12345);
                    a.gradations[0].value = g.data;
                    d.layers[0].specific = encode_vector_paint_archive(a);
                    check(source(d, q).pixel(18, 12) == (q == LightTableVectorQuality::Normal1
                                                             ? Pixel::rgba8(255, 0, 0)
                                                             : Pixel::rgba8(127, 0, 127)),
                          "zeroXY DPI140/144 reciprocal query gives raw279 rather than algebraic280 at target18");
                }
}

void textures() {
    for (auto family : {0x21200000u, 0x20800000u})
        for (int depth : {32, 64})
            for (auto q : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2})
                for (bool mixed : {false, true})
                    for (int image : {1, 32, 64})
                        for (bool compressed : {false, true}) {
                            auto d = sample(family, depth, 288, 4, mixed, 0x22100002, 0x21120001, image, compressed);
                            check(source(d, q).pixel(8, 6) ==
                                      (image == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(0, 255, 0)),
                                  "zeroXY keeps NULL-converter Texture with no extra inverse, at actual32 target");
                            d.layers[0].common.x = 4;
                            check(
                                source(d, q).pixel(10, 6) == (image == 1 ? Pixel::rgba8(0, 0, 0)
                                                              : q == LightTableVectorQuality::Normal1
                                                                  ? Pixel::rgba8(255, 255, 255)
                                                                  : Pixel::rgba8(127, 127, 255)),
                                "nonzeroXY composes fixed1/16 context inverse before Texture inverse and truncation/repeat");
                            check(source(d, q).pixel(13, 6) ==
                                      (image == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(0, 0, 255)),
                                  "adjacent Texture control distinguishes native inverse matrix order");
                            d.layers[0].common.x = 0;
                            d.layers[0].common.y = 1;
                            check(
                                source(d, q).pixel(8, 6) ==
                                    (image == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(255, 0, 0)),
                                "a Y-only converter activates scale on both Texture axes instead of normalizing it away");
                            d = sample(family, depth, 72, 4, mixed, 0x22100001, 0x21120001, image, compressed);
                            check(source(d, q).pixel(32, 24) ==
                                      (image == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(0, 255, 0)),
                                  "half-DPI NULL Texture control retains scale128 cursor");
                            d.layers[0].common.x = 4;
                            check(source(d, q).pixel(52, 24) ==
                                      (image == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(255, 0, 0)),
                                  "half-DPI translated Texture retains fixed1/16 inverse scale");
                            d.layers[0].common.x = 0;
                            d.layers[0].common.y = 1;
                            check(source(d, q).pixel(32, 24) ==
                                      (image == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(255, 0, 0)),
                                  "half-DPI Y-only converter keeps its native material branch");
                            d = sample(family, depth, 216, 4, mixed, 0x22100001, 0x21120001, image, compressed);
                            d.layers[0].common.x = 4;
                            check(source(d, q).pixel(16, 10) == (image == 1 ? Pixel::rgba8(0, 0, 0)
                                                                 : q == LightTableVectorQuality::Normal1
                                                                     ? Pixel::rgba8(255, 255, 255)
                                                                     : Pixel::rgba8(127, 127, 255)),
                                  "nonpower Texture combines staged transform/query and actual quality resolve");
                        }
}
void terminals() {
    for (auto family : {0x21200000u, 0x20800000u})
        for (auto q : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2}) {
            auto d = sample(family, 64, 288);
            auto a = decode_vector_paint_archive(d.layers[0]);
            a.faces[0].value.color = 0x8000ffff00000000ull;
            d.layers[0].specific = encode_vector_paint_archive(a);
            for (int mode : {1, 2, 3, 4, 5})
                for (int density : {0, 1, 50, 100}) {
                    d.layers[0].common.opacity_mode = mode;
                    d.layers[0].common.opacity = density;
                    constexpr std::array<unsigned, 4> alpha{0, 2, 64, 128};
                    check(source(d, q).pixel(8, 6) == Pixel::rgba8(0, 0, 255,
                                                                   mode == 2              ? 255
                                                                   : family == 0x21200000 ? 128
                                                                                          : alpha[density == 0    ? 0
                                                                                                  : density == 1  ? 1
                                                                                                  : density == 50 ? 2
                                                                                                                  : 3]),
                          "mixed-DPI reference keeps Paint density preprocessing and Select scalar/opaque terminal");
                }
            d = sample(family, 64, 288, 2);
            d.layers[0].common.x = 4;
            d.layers.push_back(inverse(d.base));
            check(source(d, q).pixel(10, 6) ==
                      (q == LightTableVectorQuality::Normal1 ? Pixel::rgba8(192, 255, 64) : Pixel::rgba8(200, 255, 56)),
                  "one resolved-cache Adjust lookup follows mixed-DPI gradient resolve");
            for (auto size : {std::array{1, 1}, std::array{257, 1}, std::array{257, 257}}) {
                d = empty(family, size[0], size[1]);
                d.layers.push_back(inverse(d.base));
                check(source(d, q).pixel(size[0] - 1, size[1] - 1) == Pixel::rgba8(0, 0, 0, 0),
                      "empty mixed-DPI Paint/Select still copies fresh A0 through inverse Adjust");
            }
            d = empty(family);
            d.layers.push_back(text());
            auto only = d;
            only.layers.erase(only.layers.begin());
            const auto raw = source(only, q), out = source(d, q);
            bool seen{};
            for (int y = 0; y < 48; ++y)
                for (int x = 0; x < 64; ++x)
                    if (raw.pixel(x, y).a) {
                        seen = true;
                        check(raw.pixel(x, y) == Pixel::rgba8(137, 145, 154, 127) &&
                                  out.pixel(x, y) == Pixel::rgba8(18, 34, 52, 127),
                              "empty mixed-DPI Paint/Select still counts for whole-source Text normalization");
                    }
            check(seen, "Text root control contains real glyph ink");
            d = sample(family, 64, 288, 2);
            d.layers[0].common.x = 4;
            const auto cache = source(d, q);
            LightTableRow row;
            row.id = 1;
            row.source = std::make_shared<const Raster>(cache);
            row.options.effective_opacity_percent = 50;
            check(LightTableScene(std::span(&row, 1)).render({0, 0, 64, 48}).pixel(10, 6) ==
                      (q == LightTableVectorQuality::Normal1 ? PreviewPixel{160, 128, 224, 127}
                                                             : PreviewPixel{156, 128, 228, 127}),
                  "later row50 consumes resolved mixed-DPI material without changing query phase");
            for (auto mode :
                 {PreviewReferenceMode::Color, PreviewReferenceMode::Monotone, PreviewReferenceMode::Halftone})
                for (bool see : {false, true}) {
                    row.options = {50, see, mode, Pixel::rgba8(20, 100, 240)};
                    const LightTableScene scene(std::span(&row, 1));
                    const auto out = scene.render({0, 0, 64, 48});
                    const auto rows = scene.render_rows(Raster(64, 48, 32, 144), {0, 0, 64, 48});
                    const auto merged = light_table_cache_behind(Raster(64, 48, 32, 144), rows, {0, 0, 64, 48});
                    for (auto at : {std::array{0, 0}, std::array{10, 6}, std::array{63, 47}}) {
                        const auto p = cache.pixel(at[0], at[1]);
                        const auto expected =
                            preview_reference_behind({},
                                                     PreviewPixel{std::uint8_t(p.r / 257), std::uint8_t(p.g / 257),
                                                                  std::uint8_t(p.b / 257), std::uint8_t(p.a / 257)},
                                                     row.options);
                        check(
                            out.pixel(at[0], at[1]) == expected &&
                                merged.pixel(at[0], at[1]) ==
                                    Pixel::rgba8(expected.r, expected.g, expected.b, expected.a),
                            "mixed-DPI material enters actual row and row-cache kernels without an extra alpha multiply");
                    }
                }
        }
}
void boundaries() {
    using namespace vector_render_detail;
    for (auto family : {0x21200000u, 0x20800000u})
        for (auto q : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2})
            for (bool mixed : {false, true}) {
                auto d = sample(family, 64, 288, 4, mixed, 0x22100001, 0x21120001, 32, true);
                d.layers[0].common.x = 4;
                const auto wire = encode_cel(d);
                std::stop_source early;
                early.request_stop();
                rejects([&] { source(d, q, early.get_token()); },
                        "pre-cancelled mixed-DPI joint source publishes nothing");
                std::stop_source late;
                cancel_on_tile = &late;
                tiles_before_stop = 0;
                rejects([&] { source(d, q, late.get_token()); },
                        "real mixed-DPI Texture/target allocation cancellation stops publication");
                cancel_on_tile = nullptr;
                check(late.stop_requested() && encode_cel(d) == wire,
                      "late cancellation fires and preserves encoded image/source bytes");
                auto bad = d;
                bad.layers[0].runtime_vector_cache_present = false;
                rejects([&] { source(bad, q); },
                        "mixed-DPI Paint/Select safely refuses null native carrier after admission");
                bad.layers[0].planes[0].common.flags[1] = 0;
                bad.layers[0].planes[0].specific = {0xff};
                rejects([&] { source(bad, q); },
                        "null and hidden child cannot bypass complete material/ownership admission");
                PreviewOptions o;
                o.reference_source = o.reference_platform_text_fonts = true;
                o.reference_vector_aa2 = q == LightTableVectorQuality::AA2;
                std::array<std::uint64_t, 2> charge{};
                PreviewScene(d, nullptr, {}, o).render_layers({0, 0, 1, 1}, charge);
                auto two = d;
                two.layers.push_back(d.layers[0]);
                for (bool storage : {false, true}) {
                    o.resources = storage ? std::array<std::uint64_t, 2>{std::uint64_t(PTRDIFF_MAX) - charge[0] - 1, 0}
                                          : std::array<std::uint64_t, 2>{0, UINT64_MAX - charge[1] - 1};
                    PreviewScene(d, nullptr, {}, o).render_layers({0, 0, 1, 1});
                    rejects([&] { PreviewScene scene(two, nullptr, {}, o); },
                            "mixed-DPI LC/Face/Texture retains aggregate storage/work seeds");
                }
                VectorRenderContext ctx{64, 48, 32,           144,
                                        32, {}, std::nullopt, q == LightTableVectorQuality::AA2 ? 2u : 1u};
                for (auto seeds : {StoredLineCacheCosts{std::uint64_t(PTRDIFF_MAX) - 1, 0},
                                   StoredLineCacheCosts{0, UINT64_MAX - 1}}) {
                    forbid_tiles = true;
                    attempted_tile = false;
                    rejects([&] { paint_reference_redraw(d.layers[0], ctx, seeds, {}); },
                            "mixed-DPI shared budget closes before Texture decompression/snapshots");
                    forbid_tiles = false;
                    check(!attempted_tile, "over-budget material never allocates physical image/cache");
                }
                d = empty(family, 257, 1);
                std::stop_source last;
                cancel_on_tile = &last;
                tiles_before_stop = 1;
                rejects([&] { source(d, q, last.get_token()); },
                        "final blank target allocation cancellation is polled before source publication");
                cancel_on_tile = nullptr;
                check(last.stop_requested(), "final blank allocation stop really fires");
                for (double dpi : {0.0, -1.0, std::numeric_limits<double>::infinity(),
                                   std::numeric_limits<double>::quiet_NaN(), 1e-300, 1e300}) {
                    d = sample(family, 32, dpi);
                    rejects([&] { source(d, q); },
                            "invalid owner DPI or derived native context remains outside bounded admission");
                }
                d = sample(family, 32, 288);
                d.layers[0].common.x = INT32_MAX / 16 + 1;
                rejects([&] { source(d, q); }, "native rawXY times16 signed overflow rejects");
            }
    for (int field : {0, 1, 2, 3}) {
        VectorRenderContext ctx{64, 48, 32, 144, 32};
        if (field == 0)
            ctx.depth = 64;
        if (field == 1)
            ctx.oversample = 4;
        if (field == 2)
            ctx.converter_fine_step = true;
        if (field == 3)
            ctx.origin = {1, 0};
        rejects([&] { stored_paint_reference_costs({}, ctx, {}, {}); },
                "private Paint reference retains target32/1x2x/no-fine/nonaffine-origin0 certificate");
    }
    VectorRenderContext ctx{64, 48, 32, 144, 32};
    check(!can_render_stored_paint_planes({}, ctx), "generic stored Paint does not acquire mixed-DPI reference scale");
    rejects([&] { prepare_paint_face_programs({}, ctx, {}, {}); },
            "generic Face program does not acquire reference-only scale");
    for (auto family : {0x21200000u, 0x20800000u}) {
        auto d = sample(family, 32, 288);
        rejects([&] { prepare_light_table_source(d); }, "default None reference keeps separate owner-helper admission");
        for (auto& p : d.layers[0].planes)
            p.common.resolution = 4608;
        const auto paper = render_cel_text_print_image(d);
        check(paper && paper->pixel(8, 6) == Pixel::rgba8(255, 255, 255),
              "ordinary mixed-DPI print still skips actual color cache instead of using direct redraw");
    }
}
}  // namespace
void observe_raster_tile(std::size_t n) {
    if (n == 262144 || n == 524288) {
        if (forbid_tiles) {
            attempted_tile = true;
            throw std::bad_alloc();
        }
        if (cancel_on_tile && n == 262144) {
            if (tiles_before_stop)
                --tiles_before_stop;
            else {
                auto* s = cancel_on_tile;
                cancel_on_tile = nullptr;
                s->request_stop();
            }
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
        solids();
        TextFontBackend fonts;
        gradients();
        reciprocal_phase();
        textures();
        terminals();
        boundaries();
        std::cout << checks << " Paint reference DPI CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        forbid_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
