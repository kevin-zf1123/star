#include "vector_document_geometry_fixture.hpp"
#include "retas/cel_text_print.hpp"
#include "retas/layer_plane.hpp"
#include "../src/canvas/cel_print_image_internal.hpp"
#include "../src/vector/render/vector_stored_line.hpp"
#include <bit>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_tile{};
std::size_t cancel_size{};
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
Raster print(const DocumentData& d, CelPrintPlaneMode mode = CelPrintPlaneMode::LayerPalette) {
    auto out = render_cel_text_print_image(d, CelPrintTextFonts::None, mode, {});
    check(bool(out), "Line/Vert/Temp LAYP graph reaches the public CPU consumer");
    return std::move(*out);
}
DocumentData single(std::uint32_t root = 0x22100000, std::uint32_t alias = 0x21210001, int depth = 32) {
    auto d = decode_cel(vector_stored_line_fixture(depth, 0, false, false, true, root, alias));
    d.layers[0].planes[0].common.color = 0xffff00000000ffffull;
    auto a = decode_vector_line_archive(d.layers[0]);
    a.lines[0].value.color = 0x8000ffff00000000ull;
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
Layer lower() {
    auto l = make_document(64, 32).layers[0];
    l.planes[0].common.opacity_mode = 4;
    l.planes[0].raster->set_pixel(16, 8, Pixel::rgba8(255, 0, 0, 64));
    return l;
}
DocumentData latent(bool black) {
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
        line.color = (i ? 0x0080000000000000ull : 0x0081000000000000ull) | (black ? 0ull
                                                                            : i   ? 0x0000ffff00000000ull
                                                                                  : 0x000000000000ffffull);
        line.archived_bounds = {64, 192, 833, 321};
        a.lines.push_back({i, line, {}});
    }
    Plane p;
    p.family = 0x21210001;
    p.common = l.common;
    Writer top, refs, bundle;
    vector_refs(top, {0, 1, 2, 3});
    vector_refs(top, {0, 1});
    vector_refs(refs, {0, 1});
    bundle.section(top.data);
    bundle.section(refs.data);
    p.specific = bundle.data;
    l.planes.push_back(p);
    a.high_water = {3, -1, 1, 1, -1, 1};
    l.specific = encode_vector_line_archive(a);
    return decode_cel(encode_cel(d));
}
void ordinary() {
    for (auto root : {0x22100000u, 0x24400000u})
        for (auto alias : {0x21210001u, 0x21220001u})
            for (int depth : {32, 64})
                for (int mode : {1, 2, 3, 4, 5})
                    for (int density : {0, 1, 50, 100})
                        for (bool visible : {false, true}) {
                            auto d = single(root, alias, depth);
                            auto& l = d.layers[0];
                            l.common.opacity_mode = mode;
                            l.common.opacity = density;
                            l.common.flags[1] = visible;
                            l.current_plane = -1;
                            l.planes[0].common.opacity_mode = 4;
                            l.planes[0].common.opacity = 0;
                            l.runtime_vector_cache_extent = {4, 5, 6, 7};
                            const auto wire = encode_cel(d);
                            const auto out = print(d);
                            check(
                                out.pixel(16, 8) == Pixel::rgba8(255, 255, 255) &&
                                    out.pixel(0, 0) == Pixel::rgba8(255, 255, 255),
                                "LAYP omits ordinary Line/Vert in every owner mode/density/visibility without selecting an active child");
                            check(encode_cel(d) == wire && l.runtime_vector_cache_extent == Rect{4, 5, 6, 7},
                                  "omitted transfer preserves saved graph and external cache extent");
                        }
    for (auto root : {0x22100000u, 0x24400000u}) {
        auto d = single(root);
        check(print(d, CelPrintPlaneMode::Color).pixel(16, 8) == Pixel::rgba8(255, 0, 0) &&
                  print(d).pixel(16, 8) == Pixel::rgba8(255, 255, 255),
              "real BYTE Common red control distinguishes LAYP skip from empty geometry");
        d = single(root, 0x21210001, 64);
        d.layers[0].common.opacity_mode = 2;
        d.layers.push_back(adjust(d.base, true));
        check(print(d, CelPrintPlaneMode::Color).pixel(16, 8) == Pixel::rgba8(0, 0, 0) &&
                  print(d).pixel(16, 8) == Pixel::rgba8(255, 255, 255),
              "LAYP skips WORD opaque inverse white-A0 cache rather than painting black");
        for (int active : {-17, -1, 0})
            for (int child : {-17, -1, 0, 999}) {
                d = single(root);
                d.current_layer = active;
                d.layers[0].current_plane = child;
                check(print(d).pixel(16, 8) == Pixel::rgba8(255, 255, 255),
                      "ordinary Line branch is independent of document and child selection");
            }
        for (int depth : {32, 64})
            for (int mode : {1, 2, 3, 4, 5}) {
                d = single(root, 0x21210001, depth);
                d.layers[0].common.opacity_mode = mode;
                d.layers.push_back(adjust(d.base, true));
                d.layers.insert(d.layers.begin(), lower());
                d.current_layer = 0;
                check(print(d).pixel(16, 8) == Pixel::rgba8(64, 64, 64),
                      "omitted Line cache cannot cover an active General gray sample even in opaque inverse mode");
                d.layers[1].runtime_vector_cache_present = false;
                check(print(d).pixel(16, 8) == Pixel::rgba8(64, 64, 64),
                      "null ordinary Line cache retains lower active General");
            }
    }
}
void temporary() {
    for (auto alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u})
        for (int depth : {32, 64})
            for (int mode : {1, 2, 3, 4, 5})
                for (int density : {0, 1, 50, 100})
                    for (int table : {0, 1, 2}) {
                        auto d = single(0x20000200, alias, depth);
                        auto& l = d.layers[0];
                        l.common.flags[1] = 0;
                        l.common.opacity_mode = mode;
                        l.common.opacity = density;
                        l.current_plane = 999;
                        l.planes[0].common.opacity_mode = 4;
                        l.planes[0].common.opacity = 0;
                        l.planes[0].common.flags[4] = 1;
                        l.planes[0].common.color = 0xffff0000ffff0000ull;
                        if (table)
                            d.layers.push_back(adjust(d.base, table == 2));
                        const auto wire = encode_cel(d);
                        const unsigned alpha = mode == 2       ? 255
                                               : density == 0  ? 0
                                               : density == 1  ? (depth == 64 ? 1 : 2)
                                               : density == 50 ? (depth == 64 ? 63 : 64)
                                                               : 128;
                        const auto expected = table == 2 ? Pixel::rgba8(255, 255, 255 - alpha)
                                                         : Pixel::rgba8(255 - alpha, 255 - alpha, 255);
                        const auto out = print(d);
                        check(
                            out.pixel(16, 8) == expected,
                            "Temp LAYP keeps saved LC color and exact BYTE/WORD density, opaque and single Adjust terminal");
                        check(out.same_pixels(print(d, CelPrintPlaneMode::Color)),
                              "Temp LayerPalette and explicit Color use identical whole-image cache terminals");
                        check(encode_cel(d) == wire,
                              "Temp LAYP does not rewrite child mode/material/selection or archive");
                    }
    for (int depth : {32, 64})
        for (int active : {-17, -1, 0})
            for (int child : {-17, -1, 0, 999}) {
                auto d = single(0x20000200, 0x21210001, depth);
                d.current_layer = active;
                d.layers[0].current_plane = child;
                check(print(d).pixel(16, 8) == Pixel::rgba8(127, 127, 255),
                      "Temp colored cache ignores active owner/child and mode4 gray gating");
            }
    for (int depth : {32, 64}) {
        auto d = single(0x20000200, 0x21210001, depth);
        d.layers[0].common.opacity = 50;
        d.layers.insert(d.layers.begin(), lower());
        d.current_layer = 0;
        check(print(d).pixel(16, 8) == (depth == 64 ? Pixel::rgba8(49, 49, 112) : Pixel::rgba8(48, 48, 112)),
              "Temp partial colored alpha precedes independent active General gray composition");
        d.layers[1].runtime_vector_cache_present = false;
        check(print(d).pixel(16, 8) == Pixel::rgba8(64, 64, 64),
              "null Temp cache does not cover lower General in LAYP");
        d = single(0x20000200, 0x21210001, depth);
        auto hidden = d.layers[0].planes[0];
        hidden.common.flags[1] = 0;
        hidden.common.opacity_mode = 4;
        Writer topology, lines, empty;
        vector_refs(topology, {});
        vector_refs(topology, {});
        vector_refs(lines, {});
        empty.section(topology.data);
        empty.section(lines.data);
        hidden.specific = empty.data;
        d.layers[0].planes.push_back(hidden);
        d.layers[0].planes[0].common.opacity_mode = 1;
        d.layers[0].current_plane = 1;
        check(print(d).pixel(16, 8) == Pixel::rgba8(127, 127, 255),
              "Temp draws visible saved siblings regardless of hidden active mode4 child");
        d.layers[0].planes[0].common.flags[1] = 0;
        check(print(d).pixel(16, 8) == Pixel::rgba8(255, 255, 255),
              "Temp retains child visibility even though owner visibility is ignored");
        d = single(0x20000200, 0x21210001, depth);
        d.layers[0].common.x = 2;
        d.layers[0].common.y = -1;
        check(print(d).pixel(18, 7) == Pixel::rgba8(127, 127, 255),
              "LAYP Temp uses raw owner XY once after local cache production");
    }
    for (bool black : {false, true})
        for (int mode : {1, 2, 4})
            for (bool inverse : {false, true}) {
                auto d = latent(black);
                d.layers[0].common.opacity_mode = mode;
                if (inverse)
                    d.layers.push_back(adjust(d.base, true));
                const auto out = print(d);
                check(out.pixel(16, 16) ==
                          (mode == 2 && !inverse ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(255, 255, 255)),
                      "LAYP retains normal1 WORD latent RGB at A0 for opaque transfer");
                check(out.pixel(0, 0) == (mode == 2 && inverse ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(255, 255, 255)),
                      "LAYP distinguishes latent black A0 from fresh white A0 under inverse tables");
                check(out.same_pixels(print(d, CelPrintPlaneMode::Color)),
                      "latent WORD whole-image equality keeps the private Temp publication policy");
            }
    auto d = latent(false);
    auto a = decode_vector_line_archive(d.layers[0]);
    a.lines[0].value.color = 0x0000ffff00000000ull;
    a.lines[1].value.color = 0x800000000000ffffull;
    d.layers[0].specific = encode_vector_line_archive(a);
    d.layers[0].common.opacity_mode = 1;
    check(print(d).pixel(16, 16) == Pixel::rgba8(255, 127, 127),
          "Temp LAYP keeps reverse LC order and source-alpha0 no-write");
}
void dpi_and_storage() {
    for (auto root : {0x22100000u, 0x24400000u, 0x20000200u})
        for (int depth : {32, 64})
            for (double dpi : {72.0, 144.0, 288.0, 432.0, 576.0, 1152.0, 2304.0, 4608.0, std::nextafter(144.0, 0.0),
                               std::nextafter(144.0, 1000.0)})
                for (int mode : {1, 2, 4}) {
                    auto d = single(root, 0x21210001, depth);
                    d.layers[0].common.resolution = dpi;
                    d.layers[0].common.opacity_mode = mode;
                    d.layers.push_back(adjust(d.base, true));
                    const auto out = print(d);
                    if (root == 0x20000200u)
                        check(out.same_pixels(print(d, CelPrintPlaneMode::Color)),
                              "Temp LAYP retains Color DPI selector/default-skip and mapped opaque policy");
                    if (dpi != 144 || root != 0x20000200u)
                        check(
                            out.pixel(16, 8) == Pixel::rgba8(255, 255, 255) &&
                                out.pixel(0, 0) == Pixel::rgba8(255, 255, 255),
                            "nonmatching RGBA DPI and ordinary LAYP skip never fill opaque paper or consume RGB tables");
                }
    for (auto root : {0x22100000u, 0x24400000u, 0x20000200u})
        for (int depth : {32, 64})
            for (bool dga : {false, true}) {
                auto d = single(root, 0x21210001, depth);
                d.dga = dga;
                d.layers[0].current_plane = -1;
                const auto wire = encode_cel(d);
                const auto reopened = decode_cel(wire);
                check(print(d).same_pixels(print(reopened)) && encode_cel(d) == wire,
                      "CEL/DGA preserves independent Line skip and Temp color under explicit LAYP");
            }
}
void resources() {
    for (auto root : {0x22100000u, 0x24400000u, 0x20000200u})
        for (int depth : {32, 64}) {
            auto d = single(root, 0x21210001, depth);
            const auto color = cel_print_detail::prepare(d, CelPrintTextFonts::None, {}),
                       layp = cel_print_detail::prepare(d, CelPrintTextFonts::None, {}, CelPrintPlaneMode::LayerPalette,
                                                        {});
            check(color && layp && layp->budget.bytes == color->budget.bytes,
                  "LAYP Line/Temp retains complete source/cache allocation accounting");
            check(root == 0x20000200u ? layp->budget.work == color->budget.work
                                      : layp->budget.work < color->budget.work,
                  "only ordinary Line final transfer work is omitted after full cache preparation");
            for (bool hidden : {false, true})
                for (std::size_t n : {std::size_t(65536), std::size_t(depth == 64 ? 524288 : 262144)}) {
                    if (n == 65536 && (hidden || root == 0x20000200u))
                        continue;
                    auto scene = d;
                    scene.layers[0].planes[0].common.flags[1] = !hidden;
                    const auto wire = encode_cel(scene);
                    std::stop_source stop;
                    cancel_size = n;
                    cancel_on_tile = &stop;
                    rejects(
                        [&] {
                            cel_print_detail::prepare(scene, CelPrintTextFonts::None, {},
                                                      CelPrintPlaneMode::LayerPalette, stop.get_token());
                        },
                        "LAYP still executes actual mask/cache and hidden blank allocation cancellation");
                    cancel_on_tile = nullptr;
                    check(stop.stop_requested() && encode_cel(scene) == wire,
                          "omitted native transfer does not bypass cancellation or mutate source");
                }
            for (bool null_cache : {false, true}) {
                auto bad = d;
                bad.layers[0].runtime_vector_cache_present = !null_cache;
                bad.layers[0].planes[0].common.flags[1] = 0;
                bad.layers[0].planes[0].specific = {0xff};
                rejects([&] { print(bad); }, "LAYP no-op/null cache preserves complete hidden ownership admission");
            }
            auto bad = d;
            auto a = decode_vector_line_archive(bad.layers[0]);
            a.lines[0].value.half_width_bits = 0x7fc12345;
            bad.layers[0].specific = encode_vector_line_archive(a);
            rejects([&] { print(bad); }, "LAYP skip still certifies numeric curve profiles");
            bad = d;
            bad.layers[0].common.width = bad.layers[0].common.height = INT32_MAX;
            forbid_tiles = true;
            attempted_tile = false;
            bool bounded{};
            try {
                print(bad);
            } catch (const std::logic_error&) {
                bounded = true;
            }
            forbid_tiles = false;
            check(bounded && !attempted_tile,
                  "LAYP omitted transfer still rejects oversized actual cache before tile allocation");
            using namespace vector_render_detail;
            const auto planes = decode_stored_line_planes(d.layers[0]);
            const VectorRenderContext ctx{d.layers[0].common.width,
                                          d.layers[0].common.height,
                                          depth,
                                          d.layers[0].common.resolution,
                                          16,
                                          {},
                                          std::nullopt,
                                          root == 0x20000200u ? 1u : 2u};
            const auto costs = [&](StoredLineCacheCosts prior) {
                return root == 0x20000200u
                           ? stored_line_output_costs(planes, ctx, StoredLineOutputSampling::Plain1x, prior)
                           : stored_line_print_cache_costs(planes, ctx, prior);
            };
            const auto cost = costs({}), seeded = costs({12345, 678});
            check(seeded.storage == cost.storage + 12345 && seeded.work == cost.work + 678,
                  "LAYP cache producer retains additive preceding source/cache work and storage");
            for (bool storage : {false, true})
                rejects(
                    [&] {
                        costs(storage ? StoredLineCacheCosts{std::uint64_t(PTRDIFF_MAX) - cost.storage + 1, 0}
                                      : StoredLineCacheCosts{0, UINT64_MAX - cost.work + 1});
                    },
                    "unchanged cache producer rejects insufficient cumulative budget even when transfer is omitted");
            bad = d;
            bad.layers[0].common.resolution = 0;
            rejects([&] { print(bad); }, "LAYP requires finite positive owner DPI before cache admission");
            bad = d;
            bad.layers[0].common.depth = 24;
            check(!render_cel_text_print_image(bad, CelPrintTextFonts::None, CelPrintPlaneMode::LayerPalette, {}),
                  "LAYP retains owner32/64 profile boundary");
            if (root != 0x20000200u) {
                bad = d;
                bad.layers[0].planes[0].family = 0x21110001;
                check(!render_cel_text_print_image(bad, CelPrintTextFonts::None, CelPrintPlaneMode::LayerPalette, {}),
                      "ordinary Line/Vert retains exact Vert child profile");
            }
        }
}
void adapter() {
}
}  // namespace
void observe_raster_tile(std::size_t n) {
    if (n == 65536 || n == 262144 || n == 524288) {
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
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
int main(int argc, char** argv) {
    try {
        ordinary();
        temporary();
        dpi_and_storage();
        resources();
        adapter();
        std::cout << checks << " CEL Line/Vert/Temp LAYP print CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        forbid_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
