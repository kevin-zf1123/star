#include "vector_document_geometry_fixture.hpp"
#include "retas/cel_text_print.hpp"
#include "retas/layer_plane.hpp"
#include "../src/canvas/cel_print_image_internal.hpp"
#include "../src/vector/render/vector_stored_line.hpp"
#include <bit>
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_word_tile{};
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
Raster print(const DocumentData& d) {
    auto out = render_cel_text_print_image(d);
    check(bool(out), "actual WORD Temp graph reaches public print core");
    return std::move(*out);
}
DocumentData single(std::uint32_t alias = 0x21210001, int depth = 64) {
    auto d = decode_cel(vector_stored_line_fixture(depth, 0, false, false, true, 0x20000200, alias));
    auto a = decode_vector_line_archive(d.layers[0]);
    a.lines[0].value.color = blue;
    d.layers[0].specific = encode_vector_line_archive(a);
    return d;
}
Layer adjust(const BaseInfo& base, bool inverse) {
    LayerCreateOptions o;
    o.family = 0x40000200;
    auto l = make_layer(base, o);
    AdjustParameters p;
    if (inverse) {
        p.kind = FilterKind::Level;
        LevelSettings s;
        s.channels[0].output_low = 255;
        s.channels[0].output_high = 0;
        p.settings = s;
    } else {
        p.kind = FilterKind::Contrast;
        p.settings = ContrastSettings{};
    }
    l.planes[0].specific = encode_adjust_parameters(p);
    return l;
}
DocumentData low_alpha(bool separate = false) {
    auto d = make_document(64, 32);
    auto& l = d.layers[0];
    l.family = 0x20000200;
    l.common.depth = 64;
    l.common.opacity_mode = 2;
    l.planes.clear();
    VectorLineArchive a;
    a.high_water.fill(-1);
    for (int i = 0; i < 2; ++i) {
        a.vertices.push_back({2 * i, {128, 256, {i}}, {}});
        a.vertices.push_back({2 * i + 1, {768, 256, {i}}, {}});
        a.subcurves.push_back({i, {2 * i, 2 * i + 1, 128, 256, i, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = i;
        m.subcurves = {i};
        m.targets = m.crosspoints = {-1, -1};
        m.scalars = {128, 256, 769, 257, 64, 192, 833, 321};
        a.models.push_back({i, m, {}});
        VectorLine line;
        line.members = {{i, 1}};
        line.half_width_bits = std::bit_cast<std::uint32_t>(48.0f);
        line.color = i ? 0x0080ffff00000000ull : 0x008100000000ffffull;
        line.archived_bounds = {64, 192, 833, 321};
        a.lines.push_back({i, line, {}});
    }
    for (int i = 0; i < (separate ? 2 : 1); ++i) {
        Plane p;
        p.family = i ? 0x21220001 : 0x21210001;
        p.common = l.common;
        Writer top, refs, bundle;
        if (separate) {
            if (i) {
                vector_refs(top, {2, 3});
                vector_refs(top, {1});
                vector_refs(refs, {1});
            } else {
                vector_refs(top, {0, 1});
                vector_refs(top, {0});
                vector_refs(refs, {0});
            }
        } else {
            vector_refs(top, {0, 1, 2, 3});
            vector_refs(top, {0, 1});
            vector_refs(refs, {0, 1});
        }
        bundle.section(top.data);
        bundle.section(refs.data);
        p.specific = bundle.data;
        l.planes.push_back(p);
    }
    a.high_water = {3, -1, 1, 1, -1, 1};
    l.specific = encode_vector_line_archive(a);
    return decode_cel(encode_cel(d));
}
void regression() {
    const auto d = low_alpha();
    const auto out = render_cel_text_print_image(d);
    check(bool(out), "actual WORD Temp cache is admitted for print");
    check(out->pixel(16, 16) == Pixel::rgba8(0, 0, 0),
          "normal1 WORD lowBYTE alpha0 retains written RGB before opaque typed transfer");
}
void latent_samples() {
    using namespace vector_render_detail;
    for (bool separate : {false, true})
        for (bool black : {false, true}) {
            auto d = low_alpha(separate);
            if (black) {
                auto a = decode_vector_line_archive(d.layers[0]);
                a.lines[0].value.color = 0x0081000000000000ull;
                a.lines[1].value.color = 0x0080000000000000ull;
                d.layers[0].specific = encode_vector_line_archive(a);
            }
            const auto wire = encode_cel(d);
            const auto g = decode_stored_line_planes(d.layers[0]);
            const VectorRenderContext ctx{64, 32, 64, 144, 16, {}, std::nullopt, 1};
            const auto cache = render_stored_temp_print_cache(g, ctx);
            check(cache.depth == 64 && cache.pixel(16, 16) == (black ? Pixel{0, 0, 0, 0} : Pixel{255, 0, 255, 0}),
                  "Temp64 cache retains exact lowWORD RGB with alpha0, including all-black samples");
            check(cache.pixel(0, 0) == Pixel{65535, 65535, 65535, 0},
                  "unwritten samples within the physical WORD cache retain fresh white A0");
            check(render_stored_line_output(g, ctx, StoredLineOutputSampling::Plain1x).pixel(16, 16) == Pixel{},
                  "ordinary Line output retains its independent alpha-only publication policy");
            auto clipped = ctx;
            clipped.clip = VectorBounds{16, 16, 17, 17};
            const auto crop = render_stored_temp_print_cache(g, clipped);
            check(crop.pixel(16, 16) == cache.pixel(16, 16) && crop.pixel(17, 16) == Pixel{},
                  "WORD Temp clip restricts publication after complete physical-block routing");
            for (int mode : {1, 2, 3, 4, 5})
                for (int density : {0, 1, 50, 100})
                    for (int table : {0, 1, 2}) {
                        auto scene = d;
                        scene.layers[0].common.opacity_mode = mode;
                        scene.layers[0].common.opacity = density;
                        if (table)
                            scene.layers.push_back(adjust(scene.base, table == 2));
                        const auto out = print(scene);
                        check(
                            out.pixel(16, 16) ==
                                (mode == 2 && table != 2 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(255, 255, 255)),
                            "A0 WORD ink remains visible only to opaque transfer, with inverse or identity tables consumed once");
                        check(out.pixel(0, 0) ==
                                  (mode == 2 && table == 2 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(255, 255, 255)),
                              "opaque present white A0 differs from latent black A0 under the same table");
                    }
            check(encode_cel(d) == wire, "latent WORD rendering preserves archived material, geometry and bytes");
        }
    auto d = low_alpha();
    auto a = decode_vector_line_archive(d.layers[0]);
    a.lines[0].value.color = 0x0000ffff00000000ull;
    a.lines[1].value.color = 0x800000000000ffffull;
    d.layers[0].specific = encode_vector_line_archive(a);
    d.layers[0].common.opacity_mode = 1;
    check(print(d).pixel(16, 16) == Pixel::rgba8(255, 127, 127),
          "reverse LC paints positive red before source alpha0, which must not erase existing WORD ink");
}
void literals() {
    for (auto alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u})
        for (int mode : {1, 2, 3, 4, 5})
            for (int density : {0, 1, 50, 100}) {
                auto d = single(alias);
                auto& l = d.layers[0];
                l.common.opacity_mode = mode;
                l.common.opacity = density;
                l.common.flags[1] = 0;
                l.runtime_vector_cache_extent = {4, 5, 6, 7};
                for (auto& p : l.planes) {
                    p.common.color = 0xffff0000ffff0000ull;
                    p.common.x = 999;
                    p.common.y = -999;
                    p.common.width = 1;
                    p.common.height = 2;
                    p.common.depth = 8;
                    p.common.resolution = 72;
                    p.common.opacity = 0;
                    p.common.opacity_mode = 5;
                }
                const auto wire = encode_cel(d);
                const unsigned alpha = mode == 2 ? 255 : density == 0 ? 0 : density == 1 ? 1 : density == 50 ? 63 : 128;
                check(print(d).pixel(16, 8) == Pixel::rgba8(255 - alpha, 255 - alpha, 255),
                      "WORD Temp uses saved LC material and outer density once across all aliases and numeric modes");
                check(encode_cel(d) == wire && l.runtime_vector_cache_extent == Rect{4, 5, 6, 7},
                      "Temp64 print does not normalize child Common fields or runtime extent");
            }
    auto d = single();
    d.layers[0].common.opacity = 50;
    auto byte = single(0x21210001, 32);
    byte.layers[0].common.opacity = 50;
    check(print(d).pixel(16, 8) == Pixel::rgba8(192, 192, 255) &&
              print(byte).pixel(16, 8) == Pixel::rgba8(191, 191, 255),
          "normal1 WORD A32768 density50 gives63 rather than BYTE A128 density64");
    const auto prepared = cel_print_detail::prepare(d, CelPrintTextFonts::None, {});
    check(prepared && prepared->pixels.pixel(16, 8) == Pixel::rgba8(192, 192, 255, 63),
          "WORD Temp alpha63 reaches the existing pre-Frame image");
    d.layers.push_back(adjust(d.base, true));
    check(print(d).pixel(16, 8) == Pixel::rgba8(255, 255, 192),
          "resolved normal1 WORD cache receives one outer BYTE Adjust mapping");
    d = single();
    auto archive = decode_vector_line_archive(d.layers[0]);
    archive.lines[0].value.color = 0x8080337722ab11ffull;
    d.layers[0].specific = encode_vector_line_archive(archive);
    d.layers[0].common.opacity = 50;
    check(print(d).pixel(16, 8) == Pixel::rgba8(197, 201, 205),
          "non-replicated WORD RGB and alpha survive cache production before typed density");
    d.layers[0].common.opacity_mode = 2;
    check(print(d).pixel(16, 8) == Pixel::rgba8(17, 34, 51), "opaque WORD terminal consumes RGB high bytes directly");
    for (bool dga : {false, true}) {
        d = single();
        d.dga = dga;
        check(print(decode_cel(encode_cel(d))).pixel(16, 8) == Pixel::rgba8(127, 127, 255),
              "actual CEL/DGA owner64 input retains the normal1 cache and typed32 paper terminal");
    }
    d = single();
    d.layers[0].common.x = 2;
    d.layers[0].common.y = -1;
    d.layers[0].common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
    check(print(d).pixel(18, 7) == Pixel::rgba8(127, 127, 255),
          "Temp64 applies raw owner XY only after local-cache rendering");
    d.layers[0].common.x = -16;
    d.layers[0].common.y = -8;
    check(print(d).pixel(0, 0) == Pixel::rgba8(127, 127, 255),
          "negative WORD cache placement clips at the paper target");
    d = single();
    d.layers[0].common.width = 17;
    d.layers[0].common.height = 9;
    check(print(d).pixel(16, 8) == Pixel::rgba8(127, 127, 255) && print(d).pixel(17, 8) == Pixel::rgba8(255, 255, 255),
          "Temp owner dimensions clip before the outer WORD transfer");
    for (unsigned kind : {0u, 1u, 2u, 3u, 4u})
        for (bool variable : {false, true})
            for (bool closed : {false, true}) {
                d = decode_cel(vector_stored_line_fixture(64, kind, variable, closed, true));
                check(print(d).pixel(16, 8) == Pixel::rgba8(0, 0, 255),
                      "saved open/closed fixed/variable WORD endpoint profiles retain native normal1");
                if (kind == 2 || kind == 4)
                    check(print(d).pixel(5, 8) == Pixel::rgba8(0, 0, 255),
                          "WORD Temp normal1 preserves saved endpoint extension");
            }
}
void stack_and_adapter() {
    for (int mode : {1, 2, 3, 4, 5}) {
        auto d = single();
        d.layers[0].common.opacity_mode = mode;
        d.layers[0].common.opacity = 50;
        auto lower = make_document(32, 24).layers[0];
        lower.planes[0].raster->set_pixel(16, 8, Pixel::rgba8(255, 0, 0));
        d.layers.insert(d.layers.begin(), lower);
        check(print(d).pixel(16, 8) == (mode == 2 ? Pixel::rgba8(0, 0, 255) : Pixel::rgba8(192, 0, 63)),
              "normal Temp modes continue lower General while opaque2 seals its WORD cache extent");
        d.layers[1].runtime_vector_cache_present = false;
        check(print(d).pixel(16, 8) == Pixel::rgba8(255, 0, 0), "null WORD Temp cache skips even opaque2");
    }
}
void failures() {
    auto d = single();
    const auto wire = encode_cel(d);
    std::stop_source late;
    cancel_on_word_tile = &late;
    rejects([&] { render_cel_text_print_image(d, CelPrintTextFonts::None, late.get_token()); },
            "late actual WORD tile cancellation rejects complete Temp print");
    cancel_on_word_tile = nullptr;
    check(late.stop_requested() && encode_cel(d) == wire,
          "Temp64 cancellation fires on524288-byte allocation and retains source bytes");
    const auto word = cel_print_detail::prepare(d, CelPrintTextFonts::None, {}),
               byte = cel_print_detail::prepare(single(0x21210001, 32), CelPrintTextFonts::None, {});
    check(word && byte && word->budget.bytes >= byte->budget.bytes + 262144,
          "WORD Temp cache joins preceding print storage at eight bytes per sample");
    using namespace vector_render_detail;
    const auto g = decode_stored_line_planes(d.layers[0]);
    const VectorRenderContext ctx{32, 24, 64, 144, 16, {}, std::nullopt, 1};
    const auto cost = stored_line_output_costs(g, ctx, StoredLineOutputSampling::Plain1x),
               seeded = stored_line_output_costs(g, ctx, StoredLineOutputSampling::Plain1x, {12345, 678});
    check(seeded.storage == cost.storage + 12345 && seeded.work == cost.work + 678,
          "WORD Plain1x print plan preserves additive preceding storage and work");
    for (bool storage : {false, true}) {
        const StoredLineCacheCosts prior = storage
                                               ? StoredLineCacheCosts{std::uint64_t(PTRDIFF_MAX) - cost.storage + 1, 0}
                                               : StoredLineCacheCosts{0, UINT64_MAX - cost.work + 1};
        rejects([&] { (void)stored_line_output_costs(g, ctx, StoredLineOutputSampling::Plain1x, prior); },
                "WORD Temp plan rejects insufficient cumulative source/cache storage or work");
    }
    d.layers[0].runtime_vector_cache_present = false;
    d.layers[0].planes[0].common.flags[1] = 0;
    d.layers[0].planes[0].specific = {0xff};
    rejects([&] { print(d); }, "hidden malformed WORD Temp still rejects when runtime cache is null");
    d = single();
    d.layers[0].common.resolution = 0;
    rejects([&] { print(d); }, "zero WORD Temp owner DPI remains invalid");
    for (auto root : {0x22100000u, 0x24400000u}) {
        d = single();
        d.layers[0].family = root;
        d.layers[0].common.depth = 24;
        check(!render_cel_text_print_image(d), "ordinary Line/Vert owner24 remains outside the print certificate");
    }
    d = single();
    d.layers[0].common.width = d.layers[0].common.height = INT32_MAX;
    attempted_tile = false;
    forbid_tiles = true;
    bool limited{};
    try {
        (void)render_cel_text_print_image(d);
    } catch (const std::logic_error&) {
        limited = true;
    }
    forbid_tiles = false;
    check(limited && !attempted_tile, "oversized WORD Temp rejects before any output/cache tile");
    d = single();
    d.base = make_document(257, 257).base;
    d.layers[0].common.width = d.layers[0].common.height = 257;
    d.layers[0].planes[0].common.flags[1] = 0;
    d.layers[0].common.opacity_mode = 2;
    d.layers.push_back(adjust(d.base, true));
    check(print(d).pixel(256, 256) == Pixel::rgba8(0, 0, 0),
          "hidden empty WORD edge cache is present white A0 for mapped opaque transfer");
}
}  // namespace
void* operator new(std::size_t n) {
    if (n == 262144 || n == 524288) {
        if (forbid_tiles) {
            attempted_tile = true;
            throw std::bad_alloc();
        }
        if (cancel_on_word_tile && n == 524288) {
            auto* s = cancel_on_word_tile;
            cancel_on_word_tile = nullptr;
            s->request_stop();
        }
    }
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
int main(int argc, char** argv) {
    try {
        regression();
        latent_samples();
        literals();
        stack_and_adapter();
        failures();
        std::cout << checks << " CEL Temp WORD cache print CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_word_tile = nullptr;
        forbid_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
