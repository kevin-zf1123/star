#include "vector_document_geometry_fixture.hpp"
#include "retas/light_table.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/layer_plane.hpp"
#include "../src/vector/render/vector_stored_line.hpp"
#include <bit>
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
constexpr std::array<unsigned, 3> families{0x22100000, 0x24400000, 0x20000200};
constexpr std::array<unsigned, 4> aliases{0x21110001, 0x21120001, 0x21210001, 0x21220001};
constexpr std::uint64_t blue = 0x80ffffff00ff00ffull;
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
DocumentData sample(unsigned family = 0x22100000, int depth = 32, double dpi = 288, unsigned alias = 0x21210001) {
    auto d = decode_cel(vector_line_fixture(depth, family, alias));
    auto& l = d.layers[0];
    l.common.resolution = dpi;
    auto a = decode_vector_line_archive(l);
    a.lines[0].value.color = blue;
    l.specific = encode_vector_line_archive(a);
    return d;
}
DocumentData empty(unsigned family, int width = 64, int height = 32) {
    auto d = make_document(width, height);
    auto& l = d.layers[0];
    l.family = family;
    l.common.resolution = 288;
    VectorLineArchive a;
    a.high_water.fill(-1);
    l.specific = encode_vector_line_archive(a);
    Writer top, refs, p;
    vector_refs(top, {});
    vector_refs(top, {});
    vector_refs(refs, {});
    p.section(top.data);
    p.section(refs.data);
    l.planes.clear();
    Plane child;
    child.family = 0x21210001;
    child.common = l.common;
    child.specific = p.data;
    l.planes.push_back(child);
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
void ratios() {

    // Raw horizontal body: x128..384, y112..144. These interior samples
    // follow the native raw/baseScale mapping, independently of cap coverage.
    constexpr std::array<double, 6> dpi{72, 216, 288, 432, 576, 1152};
    constexpr std::array<int, 6> x{31, 10, 8, 5, 4, 2}, y{16, 5, 4, 2, 2, 1};
    for (auto family : families)
        for (int depth : {32, 64})
            for (auto alias : aliases)
                for (auto q : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2})
                    for (std::size_t i = 0; i < dpi.size(); ++i) {
                        auto d = sample(family, depth, dpi[i], alias);
                        auto& l = d.layers[0];
                        l.runtime_vector_cache_extent = {4, 5, 6, 7};
                        auto opaque = decode_vector_line_archive(l);
                        opaque.lines[0].value.color = blue | 0xffff000000000000ull;
                        l.specific = encode_vector_line_archive(opaque);
                        const auto wire = encode_cel(d);
                        const auto out = source(d, q);
                        check(
                            out.depth == 32 && out.resolution == 144 && out.width == 32 && out.height == 24,
                            "mixed-DPI direct redraw uses actual document-sized32 target, independently of owner depth");
                        if (out.pixel(x[i], y[i]) !=
                            Pixel::rgba8(0, 0, 255, q == LightTableVectorQuality::AA2 && i >= 4 ? 127 : 255)) {
                            const auto p = out.pixel(x[i], y[i]);
                            std::cerr << "ratio control family=" << family << " depth=" << depth << " dpi=" << dpi[i]
                                      << " AA2=" << (q == LightTableVectorQuality::AA2) << " pixel=" << p.r / 257 << ","
                                      << p.g / 257 << "," << p.b / 257 << "," << p.a / 257 << "\n";
                        }
                        check(
                            out.pixel(x[i], y[i]) ==
                                Pixel::rgba8(0, 0, 255, q == LightTableVectorQuality::AA2 && i >= 4 ? 127 : 255),
                            "all three families and four saved LC aliases scale geometry and select high BYTE target32 pigment");
                        check(out.pixel(31, 23) == Pixel{},
                              "redraw never stretches the final resolved cache to fill the page");
                        check(encode_cel(d) == wire && l.runtime_vector_cache_extent == Rect{4, 5, 6, 7},
                              "mixed-DPI redraw preserves archive and external cache extent");
                    }
}
void placement_and_profiles() {
    for (auto family : families)
        for (int depth : {32, 64})
            for (auto q : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2}) {
                auto d = sample(family, depth);
                auto& l = d.layers[0];
                l.common.width = l.common.height = 1;
                l.common.x = 4;
                l.common.y = -2;
                l.common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
                auto& p = l.planes[0].common;
                p.width = 1;
                p.height = 2;
                p.depth = 64;
                p.resolution = 2304;
                p.x = -999;
                p.y = 999;
                p.opacity = 0;
                p.opacity_mode = 5;
                p.color = 0xffff0000ffff0000ull;
                check(
                    source(d, q).pixel(10, 3) == Pixel::rgba8(0, 0, 255, 128) && source(d, q).pixel(16, 8) == Pixel{},
                    "owner rawXY scales by target/owner DPI once; typed positions, child Common/cache metadata and owner WH do not move LC");
                l.common.resolution = 72;
                check(source(d, q).pixel(31, 12) == Pixel::rgba8(0, 0, 255, 128),
                      "half-DPI owner also scales translation, including negative Y");
                d = sample(family, depth);
                auto opaque = decode_vector_line_archive(d.layers[0]);
                opaque.lines[0].value.color = 0xffffffff00000000ull;
                d.layers[0].specific = encode_vector_line_archive(opaque);
                d.layers[0].common.x = -16;
                d.layers[0].common.y = -8;
                // Raw Y [112,144] translates to [-16,16]. Clipping at zero
                // leaves [0,16], which floors to [0,0] at S32 or [0,1] at AA2.
                // 5DEB60 exits before horizontal cleanup when no vertical edge survives.
                const auto top = q == LightTableVectorQuality::Normal1 ? Pixel{} : Pixel::rgba8(0, 0, 255);
                check(source(d, q).pixel(0, 0) == top, "top-edge clipping honors the surviving sample rows");
                d.layers[0].common.y = -7;
                check(source(d, q).pixel(0, 0) == Pixel::rgba8(0, 0, 255),
                      "a full row at the top-left survives negative translation at either sample rate");
                d = sample(family, depth);
                d.layers[0].specific = encode_vector_line_archive(opaque);
                d.base = make_document(270, 24).base;
                d.layers[0].common.x = 504;
                auto out = source(d, q);
                check(out.pixel(256, 4) == Pixel::rgba8(0, 0, 255) && out.pixel(260, 4) == Pixel::rgba8(0, 0, 255),
                      "scaled owner translation survives the target256 block boundary");
                for (bool dga : {false, true}) {
                    d = sample(family, depth, 216);
                    d.layers[0].common.x = 4;
                    d.layers[0].common.y = -2;
                    d.dga = dga;
                    check(source(decode_cel(encode_cel(d)), q).same_pixels(source(d, q)),
                          "CEL/DGA reload preserves mixed-DPI converter semantics");
                }
                for (unsigned kind : {0u, 1u, 2u, 3u, 4u})
                    for (bool variable : {false, true})
                        for (bool closed : {false, true})
                            for (double dpi : {72.0, 288.0, 504.0}) {
                                d = decode_cel(vector_stored_line_fixture(depth, kind, variable, closed, true, family));
                                d.layers[0].common.resolution = dpi;
                                const int x = dpi == 72    ? 31
                                              : dpi == 288 ? 8
                                                           : 4,
                                          y = dpi == 72    ? 16
                                              : dpi == 288 ? 4
                                                           : 2;
                                check(
                                    source(d, q).pixel(x, y) == Pixel::rgba8(0, 0, 255),
                                    "mixed DPI admits fixed/variable open/closed body and every saved endpoint kind using the actual base scale");
                            }
            }
}
void phase() {
    // Native staged M at S24 maps raw top224 to7.999999999999999,
    // not8. This deliberately distinguishes the converter from a collapsed
    // (raw+16*ownerXY)/S expression and from the NULL-converter path.
    for (auto family : families) {
        auto d = sample(family, 32, 216);
        auto& l = d.layers[0];
        l.common.x = 4;
        l.common.y = -2;
        auto a = decode_vector_line_archive(l);
        for (auto& v : a.vertices)
            v.value.y = 256;
        a.subcurves[0].value.control_y = 256;
        a.models[0].value.scalars = {128, 256, 385, 257, 64, 192, 449, 321};
        a.lines[0].value.half_width_bits = std::bit_cast<std::uint32_t>(32.0f);
        a.lines[0].value.color = 0xffffffff00000000ull;
        a.lines[0].value.archived_bounds = {64, 192, 449, 321};
        l.specific = encode_vector_line_archive(a);
        const auto normal = source(d);
        check(normal.pixel(12, 6) == Pixel{} && normal.pixel(12, 7) == Pixel::rgba8(0, 0, 255) &&
                  normal.pixel(12, 9) == Pixel::rgba8(0, 0, 255) && normal.pixel(12, 10) == Pixel::rgba8(0, 0, 255) &&
                  normal.pixel(12, 11) == Pixel{},
              "nonpower staged affine phase floors the top body edge to7");
        const auto aa = source(d, LightTableVectorQuality::AA2);
        check(aa.pixel(12, 6) == Pixel{} && aa.pixel(12, 7) == Pixel::rgba8(0, 0, 255, 127) &&
                  aa.pixel(12, 8) == Pixel::rgba8(0, 0, 255) && aa.pixel(12, 10) == Pixel::rgba8(0, 0, 255) &&
                  aa.pixel(12, 11) == Pixel{},
              "AA2 uses the staged converter phase without enabling fine body sampling");
        l.common.x = l.common.y = 0;
        check(source(d).pixel(10, 8) == Pixel{} && source(d).pixel(10, 9) == Pixel::rgba8(0, 0, 255),
              "zero rawXY retains the native NULL-converter quantization path");
        // S56 CalcInverse differs from the algebraic inverse by one ULP.
        // Saved LC gates are coarse tests, not geometric clipping windows.
        l.common.resolution = 504;
        a.models[0].value.scalars = {128, 256, 385, 257, 0, 0, 1024, 1024};
        for (auto q : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2}) {
            l.common.x = -5;
            a.lines[0].value.archived_bounds = {78, 0, 80, 1024};
            l.specific = encode_vector_line_archive(a);
            check(source(d, q).pixel(3, 4) == Pixel::rgba8(0, 0, 255),
                  "staged S56 inverse truncates positive block left to79 before saved LC gate");
            a.lines[0].value.archived_bounds.right = 79;
            l.specific = encode_vector_line_archive(a);
            check(source(d, q).pixel(3, 4) == Pixel{}, "LC right79 fails the exact coarse four-comparison gate");
            l.common.x = 5;
            a.lines[0].value.archived_bounds = {-81, 0, -79, 1024};
            l.specific = encode_vector_line_archive(a);
            check(source(d, q).pixel(6, 4) == Pixel{}, "negative S56 inverse uses truncation rather than floor");
            a.lines[0].value.archived_bounds.right = -78;
            l.specific = encode_vector_line_archive(a);
            check(source(d, q).pixel(6, 4) == Pixel::rgba8(0, 0, 255),
                  "adjacent negative saved gate admits actual in-page geometry");
        }
    }
}
void terminals_and_rows() {
    for (auto family : families)
        for (int depth : {32, 64})
            for (auto q : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2}) {
                auto d = sample(family, depth);
                constexpr std::array<unsigned, 4> alpha{0, 2, 64, 128};
                for (int mode : {1, 2, 3, 4, 5})
                    for (int density : {0, 1, 50, 100}) {
                        d.layers[0].common.opacity_mode = mode;
                        d.layers[0].common.opacity = density;
                        check(source(d, q).pixel(8, 4) == Pixel::rgba8(0, 0, 255,
                                                                       mode == 2 ? 255
                                                                                 : alpha[density == 0    ? 0
                                                                                         : density == 1  ? 1
                                                                                         : density == 50 ? 2
                                                                                                         : 3]),
                              "mixed DPI keeps the existing density/mode terminal exactly once");
                    }
                d = sample(family, depth);
                d.layers.push_back(inverse(d.base));
                check(source(d, q).pixel(8, 4) == Pixel::rgba8(255, 255, 0, 128) &&
                          source(d, q).pixel(0, 0) == Pixel::rgba8(0, 0, 0, 0),
                      "resolved scaled LC and fresh copied A0 consume assigned Adjust exactly once");
                for (auto size : {std::array{1, 1}, std::array{257, 1}, std::array{257, 257}}) {
                    d = empty(family, size[0], size[1]);
                    d.layers[0].common.depth = depth;
                    d.layers.push_back(inverse(d.base));
                    check(source(d, q).pixel(size[0] - 1, size[1] - 1) == Pixel::rgba8(0, 0, 0, 0),
                          "mixed-DPI empty saved child counts for copy and maps all fresh temporary edge blocks");
                }
                d = empty(family);
                d.layers.push_back(text());
                auto only = d;
                only.layers.erase(only.layers.begin());
                auto raw = source(only, q), combined = source(d, q);
                bool seen{};
                for (int y = 0; y < 32; ++y)
                    for (int x = 0; x < 64; ++x)
                        if (raw.pixel(x, y).a) {
                            seen = true;
                            check(raw.pixel(x, y) == Pixel::rgba8(137, 145, 154, 127) &&
                                      combined.pixel(x, y) == Pixel::rgba8(18, 34, 52, 127),
                                  "empty mixed-DPI direct owner still counts before whole-source Text normalization");
                        }
                check(seen, "root count control contains real Text ink");
                d = sample(family, depth);
                const auto cache = source(d, q);
                LightTableRow row;
                row.id = 1;
                row.source = std::make_shared<const Raster>(cache);
                row.options.effective_opacity_percent = 50;
                check(LightTableScene(std::span(&row, 1)).render({0, 0, 32, 24}).pixel(8, 4) ==
                          PreviewPixel{191, 191, 255, 64},
                      "row50 follows scaled source preparation and root terminal");
                for (auto mode :
                     {PreviewReferenceMode::Color, PreviewReferenceMode::Monotone, PreviewReferenceMode::Halftone})
                    for (bool see : {false, true}) {
                        row.options = {50, see, mode, Pixel::rgba8(20, 100, 240)};
                        const LightTableScene scene(std::span(&row, 1));
                        const auto out = scene.render({0, 0, 32, 24});
                        for (int y = 0; y < 24; ++y)
                            for (int x = 0; x < 32; ++x) {
                                const auto p = cache.pixel(x, y);
                                check(out.pixel(x, y) ==
                                          preview_reference_behind(
                                              {},
                                              PreviewPixel{std::uint8_t(p.r / 257), std::uint8_t(p.g / 257),
                                                           std::uint8_t(p.b / 257), std::uint8_t(p.a / 257)},
                                              row.options),
                                      "scaled source reaches actual row color/SeeThrough kernels");
                            }
                        const auto rows = scene.render_rows(Raster(32, 24, 32, 144), {0, 0, 32, 24});
                        check(light_table_cache_behind(Raster(32, 24, 32, 144), rows, {0, 0, 32, 24}).pixel(8, 4) ==
                                  Pixel::rgba8(out.pixel(8, 4).r, out.pixel(8, 4).g, out.pixel(8, 4).b,
                                               out.pixel(8, 4).a),
                              "scaled source row cache does not multiply alpha again");
                    }
            }
}
void boundaries() {
    using namespace vector_render_detail;
    for (auto family : families)
        for (auto q : {LightTableVectorQuality::Normal1, LightTableVectorQuality::AA2}) {
            auto d = sample(family);
            std::stop_source early;
            early.request_stop();
            rejects([&] { source(d, q, early.get_token()); }, "pre-cancelled mixed-DPI source publishes nothing");
            for (bool hidden : {false, true}) {
                d = sample(family);
                d.layers[0].planes[0].common.flags[1] = !hidden;
                const auto before = encode_cel(d);
                std::stop_source late;
                cancel_on_tile = &late;
                tiles_before_stop = 0;
                rejects([&] { source(d, q, late.get_token()); },
                        "cancellation at real redraw or fresh blank tile stops publication");
                cancel_on_tile = nullptr;
                check(late.stop_requested() && encode_cel(d) == before,
                      "mixed-DPI tile cancellation fired without mutating original input");
            }
            d = empty(family, 257, 1);
            std::stop_source last;
            cancel_on_tile = &last;
            tiles_before_stop = 1;
            rejects([&] { source(d, q, last.get_token()); },
                    "cancellation at final blank target block is checked before publication");
            cancel_on_tile = nullptr;
            check(last.stop_requested(), "last-block cancellation really fired");
            d = sample(family);
            d.layers[0].runtime_vector_cache_present = false;
            rejects([&] { source(d, q); },
                    "mixed-DPI direct redraw safely refuses absent native carrier after complete preparation");
            d.layers[0].planes[0].common.flags[1] = 0;
            d.layers[0].planes[0].specific = {0xff};
            rejects([&] { source(d, q); }, "null carrier and hidden children cannot bypass malformed graph admission");
            d = sample(family);
            auto a = decode_vector_line_archive(d.layers[0]);
            a.lines[0].value.half_width_bits = 0x7fc12345;
            d.layers[0].specific = encode_vector_line_archive(a);
            d.layers[0].planes[0].common.flags[1] = 0;
            rejects([&] { source(d, q); }, "hidden mixed-DPI profiles retain complete numeric admission");
            d = sample(family);
            d.base.lengths[0].value = INT32_MAX;
            forbid_tiles = true;
            attempted_tile = false;
            rejects([&] { source(d, q); }, "unrepresentable mixed-DPI target fails before allocation");
            forbid_tiles = false;
            check(!attempted_tile, "oversized page never allocates physical cache tiles");
            d = sample(family);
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
                        "mixed-DPI sources accumulate storage and work before output");
            }
            for (double dpi : {0.0, -1.0, std::numeric_limits<double>::infinity(),
                               std::numeric_limits<double>::quiet_NaN(), 1e-300, 1e300}) {
                d = sample(family, 32, dpi);
                rejects([&] { source(d, q); }, "nonfinite/zero/negative or unbounded derived DPI context is refused");
            }
            d = sample(family);
            d.layers[0].common.x = INT32_MAX / 16 + 1;
            rejects([&] { source(d, q); }, "native signed32 rawXY times16 overflow is outside the certificate");
        }
    const auto d = sample();
    const auto planes = decode_stored_line_planes(d.layers[0]);
    VectorRenderContext ctx{32, 24, 32, 144, 32};
    check(!can_render_stored_line_output(planes, ctx, StoredLineOutputSampling::Plain1x) &&
              !can_render_stored_line_cache_planes(planes, ctx),
          "reference-only scale does not widen generic output or display cache");
    rejects([&] { render_stored_temp_print_cache(planes, ctx); }, "Temp print retains fixed-base admission");
    for (int field : {0, 1, 2, 3}) {
        auto bad = ctx;
        if (field == 0)
            bad.depth = 64;
        if (field == 1)
            bad.converter_fine_step = true;
        if (field == 2)
            bad.origin = {1, 0};
        rejects(
            [&] {
                stored_line_reference_costs(
                    planes, bad,
                    field == 3 ? StoredLineOutputSampling::Fractional4x : StoredLineOutputSampling::Plain1x, {}, {});
            },
            "reference private context retains32/normal1-orAA2/no-fine/nonaffine-origin0 boundary");
    }
    for (auto seeds :
         {StoredLineCacheCosts{std::uint64_t(PTRDIFF_MAX) - 1, 0}, StoredLineCacheCosts{0, UINT64_MAX - 1}})
        rejects([&] { stored_line_reference_costs(planes, ctx, StoredLineOutputSampling::AA2, seeds, {}); },
                "private reference preparation preserves prior resource seeds");
    auto ordinary = sample();
    rejects([&] { prepare_light_table_source(ordinary); },
            "default None source does not inherit the explicit mixed-DPI redraw profile");
    for (auto family : {0x21200000u, 0x20800000u}) {
        auto paint = decode_cel(vector_paint_fixture(32, family));
        paint.layers[0].common.resolution = 0;
        rejects([&] { source(paint); },
                "Paint/Select retains invalid-DPI rejection independently of the reference producer");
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
        ratios();
        TextFontBackend fonts;
        placement_and_profiles();
        phase();
        terminals_and_rows();
        boundaries();
        std::cout << checks << " Line reference DPI CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        forbid_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
